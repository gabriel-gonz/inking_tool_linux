#pragma once

#include "core/presentation_session.hpp"
#include "core/slide_rect.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

// Rectángulo de la diapositiva sobre la que se dibujó cada trazo, por ID.
using StrokeSlideRects = std::map<std::string, SlideRect>;

// Trazos de una diapositiva dibujados con la misma vista: serán una imagen.
struct InkLayerPlan {
    int page_number{0};
    std::string slide_id;
    SlideRect slide_rect;
    std::vector<VectorStroke> strokes;
};

/**
 * @brief Agrupa los trazos aún no guardados en capas insertables en el editor.
 *
 * Un trazo hecho en la proyección y otro hecho en edición usan escalas
 * distintas, por eso cada vista genera su propia capa. `current` se usa para
 * los trazos sin rectángulo registrado. Devuelve std::nullopt si algún trazo
 * no puede ubicarse con certeza; en ese caso no debe insertarse ninguno.
 */
[[nodiscard]] std::optional<std::vector<InkLayerPlan>> plan_ink_layers(
    const PresentationSession& session,
    const StrokeSlideRects& stroke_rects,
    const std::optional<SlideRect>& current,
    std::string* error_out = nullptr);

[[nodiscard]] std::set<std::string> stroke_ids(const std::vector<InkLayerPlan>& layers);

}  // namespace mint_ink
