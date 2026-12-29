#include "graphics/cairo_renderer.hpp"

#ifndef _WIN32
#include <cairo/cairo-xlib.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <fstream>
#include <utility>
#include <vector>

namespace mint_ink {

namespace {

cairo_status_t append_png_bytes(void* closure, const unsigned char* data, unsigned int length) {
    auto* buffer = static_cast<std::vector<unsigned char>*>(closure);
    buffer->insert(buffer->end(), data, data + length);
    return CAIRO_STATUS_SUCCESS;
}

}  // namespace

CairoRenderer::~CairoRenderer() {
    shutdown();
}

#ifdef _WIN32
void CairoRenderer::destroy_win32_dib() {
    if (dib_bitmap_) {
        DeleteObject(dib_bitmap_);
        dib_bitmap_ = nullptr;
    }
    if (mem_dc_) {
        DeleteDC(mem_dc_);
        mem_dc_ = nullptr;
    }
    dib_bits_ = nullptr;
}

void CairoRenderer::recreate_win32_dib() {
    destroy_win32_dib();

    HDC screen_dc = GetDC(nullptr);
    mem_dc_ = CreateCompatibleDC(screen_dc);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width_;
    bmi.bmiHeader.biHeight = -height_;  // Top-down para coincidir con el orden de filas de Cairo
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    dib_bitmap_ = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &dib_bits_, nullptr, 0);
    ReleaseDC(nullptr, screen_dc);
}

bool CairoRenderer::init(HWND canvas_win, int width, int height) {
    shutdown();
    canvas_win_ = canvas_win;
    width_ = std::max(1, width);
    height_ = std::max(1, height);

    recreate_win32_dib();
    if (!dib_bitmap_ || !dib_bits_) {
        shutdown();
        return false;
    }

    backbuffer_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width_, height_);
    if (cairo_surface_status(backbuffer_) != CAIRO_STATUS_SUCCESS) {
        shutdown();
        return false;
    }
    return true;
}
#else
bool CairoRenderer::init(Display* dpy, Window canvas_win, Visual* visual, int width, int height) {
    shutdown();
    dpy_ = dpy;
    canvas_win_ = canvas_win;
    visual_ = visual;
    width_ = std::max(1, width);
    height_ = std::max(1, height);

    xlib_surface_ = cairo_xlib_surface_create(dpy_, canvas_win_, visual_, width_, height_);
    if (cairo_surface_status(xlib_surface_) != CAIRO_STATUS_SUCCESS) {
        shutdown();
        return false;
    }

    backbuffer_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width_, height_);
    if (cairo_surface_status(backbuffer_) != CAIRO_STATUS_SUCCESS) {
        shutdown();
        return false;
    }
    return true;
}
#endif

void CairoRenderer::resize(int width, int height) {
    width_ = std::max(1, width);
    height_ = std::max(1, height);
#ifdef _WIN32
    recreate_win32_dib();
#else
    if (xlib_surface_) {
        cairo_xlib_surface_set_size(xlib_surface_, width_, height_);
    }
#endif
    if (backbuffer_) {
        cairo_surface_destroy(backbuffer_);
    }
    backbuffer_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width_, height_);
}

void CairoRenderer::shutdown() {
    clear_static_snapshot();
    if (backbuffer_) {
        cairo_surface_destroy(backbuffer_);
        backbuffer_ = nullptr;
    }
#ifdef _WIN32
    destroy_win32_dib();
    canvas_win_ = nullptr;
#else
    if (xlib_surface_) {
        cairo_surface_destroy(xlib_surface_);
        xlib_surface_ = nullptr;
    }
#endif
}

void CairoRenderer::set_static_snapshot(cairo_surface_t* snapshot_owned) {
    clear_static_snapshot();
    static_snapshot_ = snapshot_owned;
}

void CairoRenderer::clear_static_snapshot() {
    if (static_snapshot_) {
        cairo_surface_destroy(static_snapshot_);
        static_snapshot_ = nullptr;
    }
}

void CairoRenderer::parse_hex_rgb(const std::string& hex, double& r, double& g, double& b) {
    if (hex.size() != 7 || hex[0] != '#') {
        r = 1.0;
        g = 0.0;
        b = 0.0;
        return;
    }
    const unsigned long val = std::strtoul(hex.c_str() + 1, nullptr, 16);
    r = static_cast<double>((val >> 16) & 0xFF) / 255.0;
    g = static_cast<double>((val >> 8) & 0xFF) / 255.0;
    b = static_cast<double>(val & 0xFF) / 255.0;
}

void CairoRenderer::draw_stroke(cairo_t* cr, const VectorStroke& stroke) {
    if (stroke.points.empty()) {
        return;
    }

    double r = 1.0;
    double g = 0.0;
    double b = 0.0;
    parse_hex_rgb(stroke.color_hex, r, g, b);

    const bool is_highlighter = (stroke.tool == ToolType::HIGHLIGHTER);
    if (is_highlighter) {
        cairo_push_group(cr);
    }

    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_source_rgba(cr, r, g, b, is_highlighter ? 1.0 : stroke.opacity);

    const auto& pts = stroke.points;
    if (pts.size() == 1) {
        const double radius = (stroke.base_width_px * pts[0].pressure) * 0.5;
        cairo_arc(cr, pts[0].x, pts[0].y, std::max(0.5, radius), 0.0, 2.0 * 3.14159265358979323846);
        cairo_fill(cr);
    } else if (is_highlighter) {
        cairo_set_line_width(cr, stroke.base_width_px);
        cairo_move_to(cr, pts[0].x, pts[0].y);
        for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
            const double mid_x = 0.5 * (pts[i].x + pts[i + 1].x);
            const double mid_y = 0.5 * (pts[i].y + pts[i + 1].y);
            cairo_curve_to(cr, pts[i].x, pts[i].y, pts[i].x, pts[i].y, mid_x, mid_y);
        }
        cairo_line_to(cr, pts.back().x, pts.back().y);
        cairo_stroke(cr);
    } else {
        for (std::size_t i = 1; i < pts.size(); ++i) {
            const double prev_x = (i == 1) ? pts[0].x : 0.5 * (pts[i - 1].x + pts[i].x);
            const double prev_y = (i == 1) ? pts[0].y : 0.5 * (pts[i - 1].y + pts[i].y);
            const double next_x = (i + 1 < pts.size()) ? 0.5 * (pts[i].x + pts[i + 1].x) : pts[i].x;
            const double next_y = (i + 1 < pts.size()) ? 0.5 * (pts[i].y + pts[i + 1].y) : pts[i].y;

            cairo_set_line_width(cr, std::max(1.0, stroke.base_width_px * pts[i].pressure));
            cairo_move_to(cr, prev_x, prev_y);
            cairo_curve_to(cr, pts[i].x, pts[i].y, pts[i].x, pts[i].y, next_x, next_y);
            cairo_stroke(cr);
        }
    }

    if (is_highlighter) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, stroke.opacity);
    }
}

void CairoRenderer::draw_laser(cairo_t* cr, const std::vector<LaserPoint>& points, int64_t now_ms) {
    if (points.empty()) {
        return;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const int64_t age = now_ms - points[i].timestamp_ms;
        if (age > kLaserDecayMs || age < 0) {
            continue;
        }
        const double life = 1.0 - (static_cast<double>(age) / static_cast<double>(kLaserDecayMs));

        if (i > 0) {
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_width(cr, 10.0 * life);
            cairo_set_source_rgba(cr, 1.0, 0.15, 0.15, 0.45 * life);
            cairo_move_to(cr, points[i - 1].x, points[i - 1].y);
            cairo_line_to(cr, points[i].x, points[i].y);
            cairo_stroke(cr);

            cairo_set_line_width(cr, 4.0 * life);
            cairo_set_source_rgba(cr, 1.0, 0.95, 0.95, 0.85 * life);
            cairo_move_to(cr, points[i - 1].x, points[i - 1].y);
            cairo_line_to(cr, points[i].x, points[i].y);
            cairo_stroke(cr);
        }
    }

    const auto& head = points.back();
    if ((now_ms - head.timestamp_ms) <= kLaserDecayMs) {
        cairo_pattern_t* pat = cairo_pattern_create_radial(head.x, head.y, 1.0, head.x, head.y, 14.0);
        cairo_pattern_add_color_stop_rgba(pat, 0.0, 1.0, 1.0, 1.0, 1.0);
        cairo_pattern_add_color_stop_rgba(pat, 0.35, 1.0, 0.2, 0.2, 0.85);
        cairo_pattern_add_color_stop_rgba(pat, 1.0, 1.0, 0.0, 0.0, 0.0);
        cairo_set_source(cr, pat);
        cairo_arc(cr, head.x, head.y, 14.0, 0.0, 2.0 * 3.14159265358979323846);
        cairo_fill(cr);
        cairo_pattern_destroy(pat);
    }
}

void CairoRenderer::draw_cursor_halo(cairo_t* cr, const CursorPosition& position) {
    cairo_save(cr);
    cairo_arc(cr, position.x, position.y, kCursorHaloRadiusPx - 1.0, 0.0, 2.0 * 3.14159265358979323846);
    cairo_set_source_rgba(cr, 1.0, 0.85, 0.0, 0.35);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 2.0);
    cairo_set_source_rgba(cr, 1.0, 0.70, 0.0, 0.85);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void CairoRenderer::render_scene(cairo_t* cr,
                                 const CanvasState& state,
                                 int width,
                                 int height,
                                 cairo_surface_t* backdrop_image,
                                 int64_t now_ms) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    switch (state.backdrop_mode()) {
        case BackdropMode::BLACK:
            cairo_set_source_rgba(cr, 0.067, 0.067, 0.067, 1.0);
            cairo_paint(cr);
            break;
        case BackdropMode::WHITE:
            cairo_set_source_rgba(cr, 0.98, 0.98, 0.98, 1.0);
            cairo_paint(cr);
            break;
        case BackdropMode::TRANSPARENT:
            if (backdrop_image) {
                cairo_set_source_surface(cr, backdrop_image, 0.0, 0.0);
                cairo_paint(cr);
            } else {
#ifdef _WIN32
		cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 1.0 / 255.0);
#else
                cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.0);
#endif
                cairo_paint(cr);
            }
            break;
    }
    cairo_restore(cr);
    (void)width;
    (void)height;

    // Recorta el recorrido de trazos al área que realmente se repinta. Sin esto
    // cada evento de movimiento recorrería todos los trazos y sus puntos.
    double clip_x0 = 0.0;
    double clip_y0 = 0.0;
    double clip_x1 = 0.0;
    double clip_y1 = 0.0;
    cairo_clip_extents(cr, &clip_x0, &clip_y0, &clip_x1, &clip_y1);
    const BoundingBox clip_box{clip_x0, clip_y0, clip_x1, clip_y1};
    auto stroke_visible = [&clip_box](const VectorStroke& stroke) {
        const double margin = std::max(stroke.base_width_px, 1.0) + 3.0;
        return stroke.bounding_box.intersects_expanded(clip_box, margin);
    };

    for (const auto& stroke : state.strokes()) {
        if (stroke_visible(stroke)) {
            draw_stroke(cr, stroke);
        }
    }
    if (state.active_stroke().has_value() && stroke_visible(*state.active_stroke())) {
        draw_stroke(cr, *state.active_stroke());
    }
    draw_laser(cr, state.laser_points(), now_ms);
    // Como el láser, el halo no forma parte de las capturas (now_ms == 0).
    if (now_ms > 0 && state.cursor_position()) {
        draw_cursor_halo(cr, *state.cursor_position());
    }
}

void CairoRenderer::render(const CanvasState& state, bool compositor_active, int64_t now_ms) {
#ifndef _WIN32
    render_region(state, compositor_active, now_ms, 0, 0, width_, height_);
    return;
#else
    if (!backbuffer_) {
        return;
    }

    cairo_surface_t* bg = (!compositor_active && state.backdrop_mode() == BackdropMode::TRANSPARENT)
                              ? static_snapshot_
                              : nullptr;

    cairo_t* back_cr = cairo_create(backbuffer_);
    render_scene(back_cr, state, width_, height_, bg, now_ms);
    cairo_destroy(back_cr);

    if (!canvas_win_ || !mem_dc_ || !dib_bitmap_ || !dib_bits_) {
        return;
    }

    cairo_surface_flush(backbuffer_);
    const unsigned char* src = cairo_image_surface_get_data(backbuffer_);
    const int src_stride = cairo_image_surface_get_stride(backbuffer_);
    auto* dst = static_cast<unsigned char*>(dib_bits_);

    for (int y = 0; y < height_; ++y) {
        std::memcpy(dst + y * width_ * 4, src + y * src_stride, static_cast<size_t>(width_ * 4));
    }

    RECT wnd_rc{};
    GetWindowRect(canvas_win_, &wnd_rc);
    POINT pt_dst{wnd_rc.left, wnd_rc.top};

    HGDIOBJ old_bmp = SelectObject(mem_dc_, dib_bitmap_);
    POINT pt_src{0, 0};
    SIZE wnd_size{width_, height_};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;  // Cairo ARGB32 ya usa alfa premultiplicado

    UpdateLayeredWindow(canvas_win_, nullptr, nullptr, &wnd_size, mem_dc_, &pt_src, 0, &blend, ULW_ALPHA);
    SelectObject(mem_dc_, old_bmp);
#endif
}

void CairoRenderer::render_region(const CanvasState& state, bool compositor_active,
                                  int64_t now_ms, int x, int y, int width, int height) {
#ifdef _WIN32
    // UpdateLayeredWindow siempre reemplaza el mapa completo; la ruta Win32
    // mantiene el repintado íntegro.
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    render(state, compositor_active, now_ms);
#else
    if (!backbuffer_ || !xlib_surface_) {
        return;
    }

    const int x0 = std::clamp(x, 0, width_);
    const int y0 = std::clamp(y, 0, height_);
    const int x1 = std::clamp(x + width, 0, width_);
    const int y1 = std::clamp(y + height, 0, height_);
    if (x1 <= x0 || y1 <= y0) {
        return;
    }

    cairo_surface_t* bg = (!compositor_active && state.backdrop_mode() == BackdropMode::TRANSPARENT)
                              ? static_snapshot_
                              : nullptr;

    cairo_t* back_cr = cairo_create(backbuffer_);
    cairo_rectangle(back_cr, x0, y0, x1 - x0, y1 - y0);
    cairo_clip(back_cr);
    render_scene(back_cr, state, width_, height_, bg, now_ms);
    cairo_destroy(back_cr);

    cairo_t* front_cr = cairo_create(xlib_surface_);
    cairo_rectangle(front_cr, x0, y0, x1 - x0, y1 - y0);
    cairo_clip(front_cr);
    cairo_set_operator(front_cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(front_cr, backbuffer_, 0.0, 0.0);
    cairo_paint(front_cr);
    cairo_destroy(front_cr);

    cairo_surface_flush(xlib_surface_);
    XFlush(dpy_);
#endif
}

bool CairoRenderer::export_annotated_png(cairo_surface_t* desktop_snapshot,
                                         const CanvasState& state,
                                         int width,
                                         int height,
                                         const std::filesystem::path& output_path,
                                         std::vector<unsigned char>* png_out,
                                         std::string* error_out) {
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, std::max(1, width), std::max(1, height));
    if (cairo_surface_status(out) != CAIRO_STATUS_SUCCESS) {
        if (error_out) *error_out = "No se pudo crear superficie para exportar PNG.";
        cairo_surface_destroy(out);
        return false;
    }

    cairo_t* cr = cairo_create(out);
    render_scene(cr, state, width, height, desktop_snapshot, 0);
    cairo_destroy(cr);

    // Encode to memory first so the same PNG can be written to disk with a
    // Unicode-safe std::ofstream(path) and reused for the clipboard.
    std::vector<unsigned char> png;
    const cairo_status_t status = cairo_surface_write_to_png_stream(out, append_png_bytes, &png);
    cairo_surface_destroy(out);

    if (status != CAIRO_STATUS_SUCCESS) {
        if (error_out) *error_out = cairo_status_to_string(status);
        return false;
    }

    std::ofstream file(output_path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        if (error_out) *error_out = "No se pudo abrir el archivo de captura.";
        return false;
    }
    file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    if (!file.good()) {
        if (error_out) *error_out = "No se pudo escribir el archivo de captura.";
        return false;
    }

    if (png_out) {
        *png_out = std::move(png);
    }
    return true;
}

void CairoRenderer::render_strokes_to_context(cairo_t* cr,
                                              const std::vector<VectorStroke>& strokes,
                                              double offset_x,
                                              double offset_y,
                                              double scale_x,
                                              double scale_y) {
    if (!cr || strokes.empty()) return;
    cairo_save(cr);
    cairo_scale(cr, scale_x, scale_y);
    cairo_translate(cr, -offset_x, -offset_y);
    for (const auto& stroke : strokes) {
        draw_stroke(cr, stroke);
    }
    cairo_restore(cr);
}

bool CairoRenderer::render_transparent_strokes_png(const std::vector<VectorStroke>& strokes,
                                                   int ref_x,
                                                   int ref_y,
                                                   int ref_w,
                                                   int ref_h,
                                                   const std::filesystem::path& output_png,
                                                   RenderedStrokesPng* out_info,
                                                   std::string* error_out) {
    if (ref_w <= 0 || ref_h <= 0) {
        if (error_out) *error_out = "Dimensiones de referencia inválidas.";
        return false;
    }

    // Recortar al área real de los trazos para no cubrir toda la diapositiva.
    bool has_bounds = false;
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    for (const auto& s : strokes) {
        if (s.points.empty()) continue;
        const auto& b = s.bounding_box;
        const double pad = std::max(8.0, s.base_width_px * 0.75 + 6.0);
        const double bx0 = b.min_x - pad;
        const double by0 = b.min_y - pad;
        const double bx1 = b.max_x + pad;
        const double by1 = b.max_y + pad;
        if (!has_bounds) {
            min_x = bx0; min_y = by0; max_x = bx1; max_y = by1; has_bounds = true;
        } else {
            min_x = std::min(min_x, bx0);
            min_y = std::min(min_y, by0);
            max_x = std::max(max_x, bx1);
            max_y = std::max(max_y, by1);
        }
    }

    const double ref_x0 = static_cast<double>(ref_x);
    const double ref_y0 = static_cast<double>(ref_y);
    const double ref_x1 = ref_x0 + static_cast<double>(ref_w);
    const double ref_y1 = ref_y0 + static_cast<double>(ref_h);

    if (!has_bounds) {
        // Nada que dibujar; no debe generar overlay.
        if (error_out) *error_out = "No hay trazos para renderizar.";
        return false;
    }

    min_x = std::max(min_x, ref_x0);
    min_y = std::max(min_y, ref_y0);
    max_x = std::min(max_x, ref_x1);
    max_y = std::min(max_y, ref_y1);
    if (max_x <= min_x || max_y <= min_y) {
        if (error_out) *error_out = "Los trazos quedan fuera del área de la diapositiva.";
        return false;
    }

    const int img_x = static_cast<int>(std::floor(min_x - ref_x0));
    const int img_y = static_cast<int>(std::floor(min_y - ref_y0));
    const int img_x2 = static_cast<int>(std::ceil(max_x - ref_x0));
    const int img_y2 = static_cast<int>(std::ceil(max_y - ref_y0));
    const int img_w = std::clamp(img_x2 - img_x, 1, ref_w);
    const int img_h = std::clamp(img_y2 - img_y, 1, ref_h);

    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, img_w, img_h);
    if (cairo_surface_status(out) != CAIRO_STATUS_SUCCESS) {
        if (error_out) *error_out = "No se pudo crear superficie transparente.";
        cairo_surface_destroy(out);
        return false;
    }

    cairo_t* cr = cairo_create(out);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    render_strokes_to_context(cr, strokes,
                              ref_x0 + static_cast<double>(img_x),
                              ref_y0 + static_cast<double>(img_y),
                              1.0, 1.0);
    cairo_destroy(cr);

    std::vector<unsigned char> png;
    const cairo_status_t status = cairo_surface_write_to_png_stream(out, append_png_bytes, &png);
    cairo_surface_destroy(out);
    if (status != CAIRO_STATUS_SUCCESS) {
        if (error_out) *error_out = cairo_status_to_string(status);
        return false;
    }

    std::ofstream file(output_png, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        if (error_out) *error_out = "No se pudo escribir PNG de anotación.";
        return false;
    }
    file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    if (!file.good()) {
        if (error_out) *error_out = "No se pudo escribir PNG de anotación.";
        return false;
    }

    if (out_info) {
        out_info->image_x = img_x;
        out_info->image_y = img_y;
        out_info->image_w = img_w;
        out_info->image_h = img_h;
    }
    return true;
}

}  // namespace mint_ink
