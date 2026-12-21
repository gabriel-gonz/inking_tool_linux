#include "core/presentation_session.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace mint_ink {

DocumentFormat detect_format_from_path(const std::string& path) {
    std::filesystem::path p(path);
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".pdf") return DocumentFormat::PDF;
    if (ext == ".pptx") return DocumentFormat::PPTX;
    return DocumentFormat::UNKNOWN;
}

bool PresentationSession::set_document(const DetectedDocument& doc, CanvasState& canvas,
                                       int canvas_w, int canvas_h,
                                       int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!doc.valid()) return false;

    if (document_.file_path == doc.file_path) {
        // Same document: update window geometry in case it moved/resized.
        document_.win_x = doc.win_x;
        document_.win_y = doc.win_y;
        document_.win_w = doc.win_w;
        document_.win_h = doc.win_h;
        document_.window_title = doc.window_title;
        return false;
    }

    if (document_.valid()) {
        sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);
    }

    document_ = doc;
    if (document_.display_name.empty()) {
        document_.display_name = std::filesystem::path(document_.file_path).filename().string();
    }
    pages_.clear();
    host_slide_ids_.clear();
    current_slide_id_.clear();
    current_page_ = 1;
    total_pages_ = 0;

    // Preserve any strokes drawn right before detection attached to page 1.
    if (!canvas.strokes().empty()) {
        sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);
    }
    return true;
}

void PresentationSession::clear_document() {
    document_ = DetectedDocument{};
    current_page_ = 1;
    total_pages_ = 0;
    pages_.clear();
    host_slide_ids_.clear();
    current_slide_id_.clear();
}

void PresentationSession::sync_current_page(const CanvasState& canvas,
                                              int canvas_w, int canvas_h,
                                              int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!document_.valid()) return;
    // Guardar siempre la entrada de la página (aunque esté vacía) para poder
    // distinguir "página tocada y limpiada" de "página no tocada" al exportar.
    PageAnnotations entry;
    entry.page_number = current_page_;
    entry.slide_id = current_slide_id_;
    entry.canvas_width = std::max(1, canvas_w);
    entry.canvas_height = std::max(1, canvas_h);
    entry.ref_x = ref_x;
    entry.ref_y = ref_y;
    entry.ref_w = ref_w > 0 ? ref_w : entry.canvas_width;
    entry.ref_h = ref_h > 0 ? ref_h : entry.canvas_height;
    entry.strokes = canvas.strokes();
    // Include the in-progress stroke in the page snapshot. It is not part of
    // strokes() until pointer-up, so omitting it loses the last pen gesture
    // when a slide change or save races with the pointer event.
    if (canvas.active_stroke().has_value() &&
        !canvas.active_stroke()->points.empty()) {
        entry.strokes.push_back(*canvas.active_stroke());
    }
    entry.touched = true;
    pages_[current_page_] = std::move(entry);
}

void PresentationSession::switch_page_from_host(
    int new_page, int host_total_pages, CanvasState& canvas,
    int canvas_w, int canvas_h, int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!document_.valid()) return;

    // Esta ruta no recibe identidades estables; no conservar asociaciones
    // anteriores que podrían pertenecer a otra secuencia del host.
    host_slide_ids_.clear();
    current_slide_id_.clear();
    for (auto& [number, annotations] : pages_) {
        (void)number;
        annotations.slide_id.clear();
    }

    // Guardar el lienzo en el índice que tenía asignado antes de recibir
    // la nueva selección. El total nuevo puede haber crecido o disminuido.
    if (new_page != current_page_) {
        sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);
    }

    total_pages_ = std::max(0, host_total_pages);
    int target = std::max(1, new_page);
    if (total_pages_ > 0) target = std::min(target, total_pages_);
    if (target == current_page_) return;

    current_page_ = target;
    auto it = pages_.find(current_page_);
    if (it != pages_.end()) {
        canvas.replace_strokes(it->second.strokes);
    } else {
        canvas.replace_strokes({});
    }
}

bool PresentationSession::switch_page_from_host(
    int new_page, const std::vector<std::string>& host_slide_ids,
    CanvasState& canvas, int canvas_w, int canvas_h,
    int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!document_.valid()) return false;

    const bool identities_valid = !host_slide_ids.empty() &&
        std::all_of(host_slide_ids.begin(), host_slide_ids.end(),
                    [](const std::string& id) { return !id.empty(); }) &&
        std::set<std::string>(host_slide_ids.begin(), host_slide_ids.end()).size() ==
            host_slide_ids.size();

    if (!identities_valid) {
        // Sin una secuencia completa y única no es seguro reindexar: mantener
        // el estado intacto evita asignar trazos a una diapositiva incorrecta.
        return false;
    }

    // Primero persistimos la página actualmente visible bajo su identidad
    // anterior. Así la tinta no se atribuye al nuevo índice tras un reorder.
    const int target = std::clamp(new_page, 1, static_cast<int>(host_slide_ids.size()));
    const std::string& target_id = host_slide_ids[static_cast<std::size_t>(target - 1)];
    const bool sequence_changed = host_slide_ids_ != host_slide_ids;
    const bool selection_changed =
        current_page_ != target || current_slide_id_ != target_id;

    // La consulta suele ejecutarse periódicamente. Si ni el orden ni la
    // selección cambiaron, no marcamos páginas como modificadas por el mero
    // hecho de sondear al host.
    if (!sequence_changed && !selection_changed) return false;

    // Guardar el canvas bajo la identidad anterior antes de reindexar.
    // En la primera sincronización no crear una página vacía como "tocada"
    // únicamente por haber consultado la selección del host.
    if (!current_slide_id_.empty() || pages_.count(current_page_) != 0 ||
        !canvas.strokes().empty() || canvas.active_stroke().has_value()) {
        sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);
    }

    // En la primera consulta no existe una secuencia anterior fiable con la
    // que reconstruir la identidad de todas las páginas. Solo podemos asociar
    // con seguridad el lienzo visible a la diapositiva que el host confirma
    // como seleccionada. Las demás entradas sin identidad se descartan para
    // evitar que una anotación ambigua aparezca en una diapositiva incorrecta.
    if (host_slide_ids_.empty()) {
        // Initial identity bootstrap: page-number entries still map to the
        // sequence present when the plugin first reported the document.
        for (auto it = pages_.begin(); it != pages_.end();) {
            if (it->first < 1 || static_cast<std::size_t>(it->first) > host_slide_ids.size()) {
                it = pages_.erase(it);
                continue;
            }
            it->second.slide_id = host_slide_ids[static_cast<std::size_t>(it->first - 1)];
            ++it;
        }
    }

    std::map<std::string, PageAnnotations> by_identity;
    for (const auto& [old_number, annotations] : pages_) {
        (void)old_number;
        if (!annotations.slide_id.empty()) {
            by_identity[annotations.slide_id] = annotations;
        }
    }

    std::map<int, PageAnnotations> remapped;
    for (std::size_t i = 0; i < host_slide_ids.size(); ++i) {
        auto found = by_identity.find(host_slide_ids[i]);
        if (found == by_identity.end()) continue;
        PageAnnotations entry = found->second;
        entry.page_number = static_cast<int>(i) + 1;
        entry.slide_id = host_slide_ids[i];
        remapped.emplace(entry.page_number, std::move(entry));
    }
    pages_ = std::move(remapped);
    host_slide_ids_ = host_slide_ids;
    total_pages_ = static_cast<int>(host_slide_ids.size());

    current_page_ = target;
    current_slide_id_ = host_slide_ids_[static_cast<std::size_t>(target - 1)];

    auto it = pages_.find(current_page_);
    if (it != pages_.end()) canvas.replace_strokes(it->second.strokes);
    else canvas.replace_strokes({});
    return true;
}

void PresentationSession::switch_page(int new_page, CanvasState& canvas,
                                      int canvas_w, int canvas_h,
                                      int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!document_.valid()) return;
    int clamped = std::max(1, new_page);
    if (total_pages_ > 0) {
        clamped = std::min(clamped, total_pages_);
    }
    if (clamped == current_page_) return;

    sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);
    current_page_ = clamped;
    current_slide_id_ = host_slide_ids_.size() >= static_cast<std::size_t>(clamped)
        ? host_slide_ids_[static_cast<std::size_t>(clamped - 1)]
        : std::string{};

    auto it = pages_.find(current_page_);
    if (it != pages_.end()) {
        canvas.replace_strokes(it->second.strokes);
    } else {
        canvas.replace_strokes({});
    }
}

int PresentationSession::insert_page_after_current(CanvasState& canvas,
                                                    int canvas_w, int canvas_h,
                                                    int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!document_.valid()) return current_page_;

    // Guarda los trazos de la página visible antes de desplazar el índice.
    sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);

    // La inserción ocurre justo después de la actual: todo lo que había detrás
    // pasa a ser una página más adelante en el documento. Conservamos las
    // identidades de las páginas existentes; la nueva aún no tiene ID del host.
    std::map<int, PageAnnotations> shifted;
    for (auto& [number, annotations] : pages_) {
        if (number > current_page_) {
            annotations.page_number = number + 1;
            shifted.emplace(number + 1, std::move(annotations));
        } else {
            shifted.emplace(number, std::move(annotations));
        }
    }
    pages_ = std::move(shifted);

    ++current_page_;
    current_slide_id_.clear();
    if (total_pages_ > 0) {
        ++total_pages_;
        if (current_page_ > total_pages_) total_pages_ = current_page_;
    }

    // La diapositiva nueva está vacía: el lienzo debe arrancar sin trazos.
    canvas.replace_strokes({});
    return current_page_;
}

void PresentationSession::set_total_pages(int total_pages) {
    total_pages_ = std::max(0, total_pages);
    if (total_pages_ > 0 && current_page_ > total_pages_) {
        current_page_ = total_pages_;
        current_slide_id_ = host_slide_ids_.size() >= static_cast<std::size_t>(current_page_)
            ? host_slide_ids_[static_cast<std::size_t>(current_page_ - 1)]
            : std::string{};
    }
}

void PresentationSession::reconcile_total_pages(int total_pages, CanvasState& canvas) {
    if (total_pages <= 0) return;

    total_pages_ = total_pages;
    if (current_page_ > total_pages_) {
        current_page_ = total_pages_;
        current_slide_id_ = host_slide_ids_.size() >= static_cast<std::size_t>(current_page_)
            ? host_slide_ids_[static_cast<std::size_t>(current_page_ - 1)]
            : std::string{};
        const auto current = pages_.find(current_page_);
        canvas.replace_strokes(current == pages_.end()
            ? std::vector<VectorStroke>{}
            : current->second.strokes);
    }

    // A reopened/replaced PPTX can have fewer slides than the previous
    // document version. Never export annotations against non-existent indices.
    pages_.erase(pages_.upper_bound(total_pages_), pages_.end());
}

bool PresentationSession::has_any_annotations() const noexcept {
    for (const auto& [page, ann] : pages_) {
        (void)page;
        if (!ann.strokes.empty()) return true;
    }
    return false;
}

std::filesystem::path PresentationSession::annotated_output_path() const {
    if (!document_.valid()) return {};
    return std::filesystem::path(document_.file_path);
}

}  // namespace mint_ink
