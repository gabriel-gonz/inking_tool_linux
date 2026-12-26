#pragma once

#include <algorithm>

namespace mint_ink {

// Rectángulo del documento expresado respecto al monitor que contiene el overlay.
// Mantiene la política de recorte usada por la sincronización de páginas.
struct PresentationViewport {
    int x{0};
    int y{0};
    int width{0};
    int height{0};
};

[[nodiscard]] inline PresentationViewport make_presentation_viewport(
    int window_x, int window_y, int window_width, int window_height,
    int monitor_x, int monitor_y, int monitor_width, int monitor_height) noexcept {
    PresentationViewport viewport;
    viewport.x = std::max(0, window_x - monitor_x);
    viewport.y = std::max(0, window_y - monitor_y);
    viewport.width = window_width > 0
        ? std::min(window_width, monitor_width - viewport.x)
        : monitor_width;
    viewport.height = window_height > 0
        ? std::min(window_height, monitor_height - viewport.y)
        : monitor_height;
    return viewport;
}

}  // namespace mint_ink
