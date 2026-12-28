#pragma once

#include "core/pdf_page_locator.hpp"
#include "export/pdf_pages.hpp"

#include <filesystem>
#include <future>
#include <map>
#include <string>
#include <utility>

namespace mint_ink {

/**
 * @brief Recuerda sobre qué páginas del PDF se dibujó cada trazo.
 *
 * La captura se toma al empezar el trazo, así que el desplazamiento y el zoom
 * de ese momento quedan registrados. La búsqueda corre en segundo plano.
 */
class PdfPlacementRecorder {
public:
    void record(const std::string& stroke_id, const std::string& pdf_path,
                GrayThumbnail screen, double near_x) {
        std::error_code ec;
        const auto modified = std::filesystem::last_write_time(pdf_path, ec);
        if (pdf_path != path_ || modified != modified_) {
            path_ = pdf_path;
            modified_ = modified;
            pages_ = std::async(std::launch::async, render_pdf_pages_gray, pdf_path).share();
        }
        pending_[stroke_id] = std::async(
            std::launch::async,
            [pages = pages_, screen = std::move(screen), near_x]() {
                return locate_pdf_pages(screen, pages.get(), near_x);
            });
    }

    // Espera a las búsquedas pendientes y devuelve todo lo registrado.
    [[nodiscard]] const PdfStrokePlacements& collect() {
        for (auto& [id, result] : pending_) placements_[id] = result.get();
        pending_.clear();
        return placements_;
    }

private:
    std::string path_;
    std::filesystem::file_time_type modified_{};
    std::shared_future<std::vector<GrayThumbnail>> pages_;
    std::map<std::string, std::future<std::vector<PdfPageRect>>> pending_;
    PdfStrokePlacements placements_;
};

}  // namespace mint_ink
