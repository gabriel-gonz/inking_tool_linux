#include "core/presentation_session.hpp"
#include "core/slide_identity_reconciler.hpp"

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
    if (ext == ".pptm") return DocumentFormat::PPTM;
    return DocumentFormat::UNKNOWN;
}

bool PresentationSession::set_document(const DetectedDocument& doc, CanvasState& canvas,
                                       int canvas_w, int canvas_h,
                                       int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!doc.valid()) return false;
    const Viewport view{canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h};

    if (document_.file_path == doc.file_path) {
        // Same document: update window geometry in case it moved/resized.
        document_.win_x = doc.win_x;
        document_.win_y = doc.win_y;
        document_.win_w = doc.win_w;
        document_.win_h = doc.win_h;
        document_.window_title = doc.window_title;
        document_.window_class = doc.window_class;
        document_.native_window_id = doc.native_window_id;
        view_ = view;
        return false;
    }

    const bool switching = document_.valid();
    if (switching) park_current(canvas);
    // Lo dibujado antes de detectar el primer documento pertenece a este; al
    // cambiar de documento, la tinta visible es del anterior.
    auto drawn = switching ? std::vector<VectorStroke>{} : canvas.strokes();

    const auto parked = pending_session(doc.file_path);
    if (parked) {
        pending_.erase(doc.file_path);
        auto others = std::move(pending_);
        *this = *parked;
        pending_ = std::move(others);
        auto strokes = pages_[current_page_].strokes;
        strokes.insert(strokes.end(), drawn.begin(), drawn.end());
        canvas.replace_strokes(std::move(strokes));
    } else {
        pages_.clear();
        host_slide_ids_.clear();
        current_slide_id_.clear();
        saved_stroke_ids_.clear();
        current_page_ = 1;
        total_pages_ = 0;
        canvas.replace_strokes(std::move(drawn));
    }

    document_ = doc;
    if (document_.display_name.empty()) {
        document_.display_name = std::filesystem::path(document_.file_path).filename().string();
    }
    view_ = view;

    // Preserve any strokes drawn right before detection attached to page 1.
    if (!parked && !canvas.strokes().empty()) {
        sync_current_page(canvas, canvas_w, canvas_h, ref_x, ref_y, ref_w, ref_h);
    }
    return true;
}

void PresentationSession::park_current(const CanvasState& canvas) {
    sync_current_page(canvas, view_.canvas_w, view_.canvas_h,
                      view_.ref_x, view_.ref_y, view_.ref_w, view_.ref_h);
    // La tinta de un PDF no se puede guardar, pero se conserva al volver a él.
    const bool keep = can_save_annotations(document_.format)
        ? has_unsaved_annotations(canvas)
        : !annotation_stroke_ids(canvas).empty();
    if (!keep) return;
    auto copy = std::make_shared<PresentationSession>(*this);
    copy->pending_.clear();
    pending_[document_.file_path] = std::move(copy);
}

std::vector<std::string> PresentationSession::pending_documents() const {
    std::vector<std::string> paths;
    for (const auto& [path, session] : pending_) {
        if (can_save_annotations(session->document().format)) paths.push_back(path);
    }
    return paths;
}

std::shared_ptr<const PresentationSession> PresentationSession::pending_session(
    const std::string& path) const {
    const auto it = pending_.find(path);
    return it == pending_.end() ? nullptr : it->second;
}

void PresentationSession::discard_pending(const std::string& path) {
    pending_.erase(path);
}

void PresentationSession::clear_document() {
    document_ = DetectedDocument{};
    current_page_ = 1;
    total_pages_ = 0;
    pages_.clear();
    host_slide_ids_.clear();
    current_slide_id_.clear();
    saved_stroke_ids_.clear();
}

std::vector<std::string> PresentationSession::annotation_stroke_ids(
    const CanvasState& canvas) const {
    std::vector<std::string> ids;
    if (!document_.valid()) return ids;
    for (const auto& [number, annotations] : pages_) {
        if (number == current_page_) continue;
        for (const auto& stroke : annotations.strokes) ids.push_back(stroke.id);
    }
    for (const auto& stroke : canvas.strokes()) ids.push_back(stroke.id);
    if (canvas.active_stroke().has_value() && !canvas.active_stroke()->points.empty()) {
        ids.push_back(canvas.active_stroke()->id);
    }
    return ids;
}

void PresentationSession::mark_annotations_saved(const CanvasState& canvas) {
    for (auto& id : annotation_stroke_ids(canvas)) saved_stroke_ids_.insert(std::move(id));
}

bool PresentationSession::has_unsaved_annotations(const CanvasState& canvas) const {
    // Sin guardado posible no hay nada pendiente por lo que preguntar.
    if (!can_save_annotations(document_.format)) return false;
    const auto ids = annotation_stroke_ids(canvas);
    return std::any_of(ids.begin(), ids.end(), [&](const std::string& id) {
        return saved_stroke_ids_.count(id) == 0;
    });
}

void PresentationSession::activate_page(int page, CanvasState& canvas) {
    current_page_ = page;
    current_slide_id_ = host_slide_ids_.size() >= static_cast<std::size_t>(page)
        ? host_slide_ids_[static_cast<std::size_t>(page - 1)]
        : std::string{};

    const auto it = pages_.find(current_page_);
    if (it != pages_.end()) {
        canvas.replace_strokes(it->second.strokes);
    } else {
        canvas.replace_strokes({});
    }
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

    activate_page(target, canvas);
}

bool PresentationSession::switch_page_from_host(
    int new_page, const std::vector<std::string>& host_slide_ids,
    CanvasState& canvas, int canvas_w, int canvas_h,
    int ref_x, int ref_y, int ref_w, int ref_h) {
    if (!document_.valid()) return false;

    if (!SlideIdentityReconciler::is_valid_sequence(host_slide_ids)) {
        // Sin una secuencia completa y única no es seguro reindexar: mantener
        // el estado intacto evita asignar trazos a una diapositiva incorrecta.
        return false;
    }

    // La sesión persiste la tinta bajo la identidad anterior. La política de
    // bootstrap y remapeo vive en SlideIdentityReconciler, no en el host.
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

    // En la primera sincronización no podemos deducir la identidad de
    // páginas antiguas a partir de su índice. Solo la página que coincide
    // con la selección confirmada por el host puede conservar su tinta.
    // Las demás entradas legacy se descartan para evitar transferencias.
    if (host_slide_ids_.empty()) {
        std::map<int, PageAnnotations> confirmed_pages;
        if (current_page_ == target) {
            const auto current = pages_.find(current_page_);
            if (current != pages_.end()) {
                confirmed_pages.emplace(current->first, current->second);
            }
        }
        pages_ = std::move(confirmed_pages);
    }

    pages_ = SlideIdentityReconciler::reconcile(
        pages_, host_slide_ids_, host_slide_ids);
    host_slide_ids_ = host_slide_ids;
    total_pages_ = static_cast<int>(host_slide_ids.size());

    activate_page(target, canvas);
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
    activate_page(clamped, canvas);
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

void PresentationSession::clear_saved_annotations(CanvasState& canvas) {
    pages_.clear();
    canvas.replace_strokes({});
}

void PresentationSession::remove_annotations(
    const std::set<std::string>& stroke_ids, CanvasState& canvas) {
    const auto is_removed = [&](const VectorStroke& stroke) {
        return stroke_ids.count(stroke.id) != 0;
    };
    for (auto it = pages_.begin(); it != pages_.end();) {
        auto& strokes = it->second.strokes;
        strokes.erase(std::remove_if(strokes.begin(), strokes.end(), is_removed), strokes.end());
        it = strokes.empty() ? pages_.erase(it) : std::next(it);
    }
    auto remaining = canvas.strokes();
    const auto first_removed = std::remove_if(remaining.begin(), remaining.end(), is_removed);
    if (first_removed == remaining.end()) return;
    remaining.erase(first_removed, remaining.end());
    canvas.replace_strokes(std::move(remaining));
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
        activate_page(total_pages_, canvas);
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
