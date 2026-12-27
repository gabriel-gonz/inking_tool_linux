#include "core/ink_layer_plan.hpp"

#include <algorithm>

namespace mint_ink {

std::optional<std::vector<InkLayerPlan>> plan_ink_layers(
    const PresentationSession& session,
    const StrokeSlideRects& stroke_rects,
    const std::optional<SlideRect>& current,
    std::string* error_out) {
    auto fail = [&](std::string message) {
        if (error_out) *error_out = std::move(message);
        return std::nullopt;
    };

    std::vector<InkLayerPlan> layers;
    for (const auto& [page, annotations] : session.pages()) {
        const auto first_of_page = layers.size();
        for (const auto& stroke : annotations.strokes) {
            if (stroke.points.empty() || session.is_stroke_saved(stroke.id)) continue;
            if (annotations.slide_id.empty()) {
                return fail("El editor no identificó la diapositiva " +
                            std::to_string(page) + ".");
            }
            const auto recorded = stroke_rects.find(stroke.id);
            const SlideRect rect = recorded != stroke_rects.end()
                ? recorded->second : current.value_or(SlideRect{});
            if (!rect.valid()) {
                return fail("No se pudo ubicar en pantalla la diapositiva " +
                            std::to_string(page) + ".");
            }
            const auto same_view = std::find_if(
                layers.begin() + static_cast<std::ptrdiff_t>(first_of_page), layers.end(),
                [&](const InkLayerPlan& layer) { return layer.slide_rect.same_as(rect); });
            if (same_view != layers.end()) {
                same_view->strokes.push_back(stroke);
            } else {
                layers.push_back({page, annotations.slide_id, rect, {stroke}});
            }
        }
    }
    return layers;
}

std::set<std::string> stroke_ids(const std::vector<InkLayerPlan>& layers) {
    std::set<std::string> ids;
    for (const auto& layer : layers) {
        for (const auto& stroke : layer.strokes) ids.insert(stroke.id);
    }
    return ids;
}

}  // namespace mint_ink
