#pragma once

#include "core/canvas_state.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#else
#include "platform/x11/xrandr_monitor.hpp"
#include <X11/Xlib.h>
#endif

#include <cairo/cairo.h>

#include <filesystem>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Renders vector strokes, uniform-alpha highlighter groups, laser decay, and backdrops via Cairo.
 */
class CairoRenderer {
public:
    CairoRenderer() = default;
    ~CairoRenderer();

    CairoRenderer(const CairoRenderer&) = delete;
    CairoRenderer& operator=(const CairoRenderer&) = delete;

#ifdef _WIN32
    bool init(HWND canvas_win, int width, int height);
#else
    bool init(Display* dpy, Window canvas_win, Visual* visual, int width, int height);
#endif
    void resize(int width, int height);
    void shutdown();

    void set_static_snapshot(cairo_surface_t* snapshot_owned);
    void clear_static_snapshot();

    void render(const CanvasState& state, bool compositor_active, int64_t now_ms);

    /**
     * @brief Repaints only the given rectangle.
     *
     * Drawing at pointer speed otherwise forces a full-surface transfer on every
     * motion event. Passing the damage rectangle keeps the native surface update
     * proportional to the newly drawn area.
     */
    void render_region(const CanvasState& state, bool compositor_active, int64_t now_ms,
                       int x, int y, int width, int height);

    [[nodiscard]] static bool export_annotated_png(
        cairo_surface_t* desktop_snapshot,
        const CanvasState& state,
        int width,
        int height,
        const std::filesystem::path& output_path,
        std::vector<unsigned char>* png_out = nullptr,
        std::string* error_out = nullptr);

    static void render_strokes_to_context(
        cairo_t* cr,
        const std::vector<VectorStroke>& strokes,
        double offset_x,
        double offset_y,
        double scale_x,
        double scale_y);

    struct RenderedStrokesPng {
        int image_x{0};
        int image_y{0};
        int image_w{0};
        int image_h{0};
    };

    [[nodiscard]] static bool render_transparent_strokes_png(
        const std::vector<VectorStroke>& strokes,
        int ref_x,
        int ref_y,
        int ref_w,
        int ref_h,
        const std::filesystem::path& output_png,
        RenderedStrokesPng* out_info = nullptr,
        std::string* error_out = nullptr);

private:
#ifdef _WIN32
    HWND canvas_win_{nullptr};
    HDC mem_dc_{nullptr};
    HBITMAP dib_bitmap_{nullptr};
    void* dib_bits_{nullptr};

    void recreate_win32_dib();
    void destroy_win32_dib();
#else
    Display* dpy_{nullptr};
    Window canvas_win_{None};
    Visual* visual_{nullptr};
    cairo_surface_t* xlib_surface_{nullptr};
#endif

    int width_{1};
    int height_{1};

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
    static void draw_cursor_halo(cairo_t* cr, const CursorPosition& position);
    static void parse_hex_rgb(const std::string& hex, double& r, double& g, double& b);
};

}  // namespace mint_ink