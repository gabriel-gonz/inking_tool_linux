#pragma once

#include "core/presentation_viewport.hpp"

#include <algorithm>
#include <cmath>

namespace mint_ink {

// Rectángulo que ocupa la diapositiva (no la ventana del editor), en las
// mismas coordenadas que los trazos.
struct SlideRect {
    double x{0.0};
    double y{0.0};
    double width{0.0};
    double height{0.0};

    [[nodiscard]] bool valid() const noexcept {
        return std::isfinite(x) && std::isfinite(y) &&
               std::isfinite(width) && std::isfinite(height) &&
               width >= 20.0 && height >= 20.0;
    }

    [[nodiscard]] bool same_as(const SlideRect& other) const noexcept {
        constexpr double kTolerance = 0.5;
        return std::abs(x - other.x) < kTolerance && std::abs(y - other.y) < kTolerance &&
               std::abs(width - other.width) < kTolerance &&
               std::abs(height - other.height) < kTolerance;
    }
};

// Diapositiva proyectada: centrada en el área y sin deformar.
[[nodiscard]] inline SlideRect fit_slide_rect(
    const PresentationViewport& area, double aspect) noexcept {
    if (area.width <= 0 || area.height <= 0 || !(aspect > 0.0)) return {};
    const double width = std::min<double>(area.width, area.height * aspect);
    const double height = width / aspect;
    return {area.x + (area.width - width) / 2.0,
            area.y + (area.height - height) / 2.0, width, height};
}

}  // namespace mint_ink
