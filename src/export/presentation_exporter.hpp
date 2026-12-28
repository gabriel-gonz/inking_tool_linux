#pragma once

#include "core/pdf_page_locator.hpp"
#include "core/presentation_session.hpp"

#include <filesystem>
#include <string>

namespace mint_ink {

class PresentationExporter {
public:
    /**
     * @brief Exports all per-page annotations into a copy of the .pdf, .pptx or .pptm file.
     *
     * Con `pdf_placements`, los trazos de un PDF se colocan respecto a la página
     * sobre la que se dibujaron; sin él, respecto a la ventana del visor.
     */
    [[nodiscard]] static bool export_annotated(const PresentationSession& session,
                                               std::filesystem::path* out_path = nullptr,
                                               std::string* error_out = nullptr,
                                               const PdfStrokePlacements* pdf_placements = nullptr);
};

}  // namespace mint_ink
