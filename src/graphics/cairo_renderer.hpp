#pragma once

#include "core/canvas_state.hpp"
#include "platform/x11/xrandr_monitor.hpp"

#include <X11/Xlib.h>
#include <cairo/cairo.h>

#include <string>

namespace mint_ink {

/**
 * @brief Renders vector strokes, uniform-alpha highlighter groups, laser decay, and backdrops via Cairo X11/XRender.
 */
class CairoRenderer {
public:
    CairoRenderer() = default;
    ~CairoRenderer();

    CairoRenderer(const CairoRenderer&) = delete;
    CairoRenderer& operator=(const CairoRenderer&) = delete;

    bool init(Display* dpy, Window canvas_win, Visual* visual, int width, int height);
    void resize(int width, int height);
    void shutdown();

    void set_static_snapshot(cairo_surface_t* snapshot_owned);
    void clear_static_snapshot();

    void render(const CanvasState& state, bool compositor_active, int64_t now_ms);

    [[nodiscard]] static bool export_annotated_png(
        cairo_surface_t* desktop_snapshot,
        const CanvasState& state,
        int width,
        int height,
        const std::string& output_path,
        std::string* error_out = nullptr);

private:
    Display* dpy_{nullptr};
    Window canvas_win_{None};
    Visual* visual_{nullptr};
    int width_{1};
    int height_{1};

    cairo_surface_t* xlib_surface_{nullptr};
    cairo_surface_t* backbuffer_{nullptr};
    cairo_surface_t* static_snapshot_{nullptr};

    static void render_scene(
        cairo_t* cr,
        const CanvasState& state,
        int width,
        int height,
        cairo_surface_t* backdrop_image,
        int64_t now_ms);

    static void draw_stroke(cairo_t* cr, const VectorStroke& stroke);
    static void draw_laser(cairo_t* cr, const std::vector<LaserPoint>& points, int64_t now_ms);
    static void parse_hex_rgb(const std::string& hex, double& r, double& g, double& b);
};

}  // namespace mint_ink
