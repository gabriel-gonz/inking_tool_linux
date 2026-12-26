#pragma once

#include "core/canvas_state.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

enum class DocumentFormat {
    UNKNOWN,
    PDF,
    PPTX,
    PPTM
};

struct DetectedDocument {
    std::string file_path;
    std::string display_name;
    DocumentFormat format{DocumentFormat::UNKNOWN};
    int win_x{0};
    int win_y{0};
    int win_w{0};
    int win_h{0};
    std::string window_title;
    std::string window_class;
    // Native window identity for host APIs (HWND on Windows); zero elsewhere.
    std::uintptr_t native_window_id{0};

    [[nodiscard]] bool valid() const noexcept {
        return !file_path.empty() && format != DocumentFormat::UNKNOWN;
    }
};

struct PageAnnotations {
    int page_number{1};
    // Identidad estable proporcionada por la aplicación anfitriona (si existe).
    std::string slide_id;
    int canvas_width{1};
    int canvas_height{1};
    int ref_x{0};
    int ref_y{0};
    int ref_w{0};
    int ref_h{0};
    bool touched{false}; // true = el usuario modificó esta página en esta sesión
    std::vector<VectorStroke> strokes;
};

/**
 * @brief Tracks the automatically detected presentation/PDF and stores per-page ink strokes.
 */
class PresentationSession {
public:
    bool set_document(const DetectedDocument& doc, CanvasState& canvas,
                      int canvas_w, int canvas_h,
                      int ref_x, int ref_y, int ref_w, int ref_h);

    void clear_document();

    void switch_page(int new_page, CanvasState& canvas,
                     int canvas_w, int canvas_h,
                     int ref_x, int ref_y, int ref_w, int ref_h);

    // Cambia a la diapositiva confirmada por la aplicación anfitriona y
    // actualiza el total sin clamping prematuro del índice anterior.
    void switch_page_from_host(int new_page, int host_total_pages,
                               CanvasState& canvas,
                               int canvas_w, int canvas_h,
                               int ref_x, int ref_y, int ref_w, int ref_h);

    // Variante con el orden completo de identidades estables del host.
    // Reindexa las anotaciones existentes al insertar, eliminar o reordenar
    // diapositivas sin cambiar la diapositiva a la que pertenecen.
    bool switch_page_from_host(int new_page,
                               const std::vector<std::string>& host_slide_ids,
                               CanvasState& canvas,
                               int canvas_w, int canvas_h,
                               int ref_x, int ref_y, int ref_w, int ref_h);

    /**
     * @brief Records a slide inserted in the editor just after the current one.
     *
     * Saves the ink currently on the canvas, shifts annotations of later pages
     * by one, grows the page count and clears the canvas for the new blank page.
     * Returns the 1-based number of the inserted page.
     */
    int insert_page_after_current(CanvasState& canvas,
                                  int canvas_w, int canvas_h,
                                  int ref_x, int ref_y, int ref_w, int ref_h);

    void sync_current_page(const CanvasState& canvas,
                           int canvas_w, int canvas_h,
                           int ref_x, int ref_y, int ref_w, int ref_h);

    // Clears only annotations confirmed as persisted by the host application.
    // Keeps the active document, slide sequence and current page identity.
    void clear_saved_annotations(CanvasState& canvas);

    void set_total_pages(int total_pages);

    // Reconciles session indices with a freshly reloaded document sequence.
    // Pages beyond the new end are discarded and the visible canvas is updated.
    void reconcile_total_pages(int total_pages, CanvasState& canvas);

    [[nodiscard]] bool has_document() const noexcept { return document_.valid(); }
    [[nodiscard]] const DetectedDocument& document() const noexcept { return document_; }
    [[nodiscard]] int current_page() const noexcept { return current_page_; }
    [[nodiscard]] int total_pages() const noexcept { return total_pages_; }
    [[nodiscard]] const std::map<int, PageAnnotations>& pages() const noexcept { return pages_; }
    [[nodiscard]] bool has_any_annotations() const noexcept;

    [[nodiscard]] std::filesystem::path annotated_output_path() const;

private:
    // Applies the selected page identity and restores its saved ink to the canvas.
    void activate_page(int page, CanvasState& canvas);

    DetectedDocument document_{};
    int current_page_{1};
    int total_pages_{0};
    std::map<int, PageAnnotations> pages_;
    std::vector<std::string> host_slide_ids_;
    std::string current_slide_id_;
};

[[nodiscard]] DocumentFormat detect_format_from_path(const std::string& path);

}  // namespace mint_ink
