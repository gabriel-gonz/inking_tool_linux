#pragma once

#include "platform/x11/xrandr_monitor.hpp"

#include <X11/Xlib.h>
#include <cairo/cairo.h>

#include <string>

namespace mint_ink {

[[nodiscard]] bool is_wayland_session();

/**
 * @brief Manages the dedicated X11 connection, 32-bit ARGB canvas window, compositor watch, and XFixes input shape.
 */
class X11OverlaySession {
public:
    X11OverlaySession() = default;
    ~X11OverlaySession();

    X11OverlaySession(const X11OverlaySession&) = delete;
    X11OverlaySession& operator=(const X11OverlaySession&) = delete;

    [[nodiscard]] bool init(const MonitorRect& initial_monitor, std::string* error_out = nullptr);
    void shutdown();

    void set_interactive(bool interactive, const MonitorRect* toolbar_hole = nullptr);
    void reposition(const MonitorRect& monitor);
    void raise_window();
    void raise_external_window(Window win);

    [[nodiscard]] MonitorRect window_root_rect(Window win) const;
    // Posición del puntero en coordenadas de la raíz, esté sobre la ventana que esté.
    [[nodiscard]] bool query_pointer(int& x, int& y) const;

    [[nodiscard]] bool check_compositor_active() const;
    void refresh_compositor_state();

    /**
     * @brief Captures root window pixels in the given monitor rectangle into a Cairo ARGB32/RGB24 image surface.
     */
    [[nodiscard]] cairo_surface_t* capture_root_rect(const MonitorRect& rect) const;

    [[nodiscard]] Display* display() const noexcept { return dpy_; }
    [[nodiscard]] Window canvas_window() const noexcept { return canvas_win_; }
    [[nodiscard]] Visual* argb_visual() const noexcept { return argb_visual_; }
    [[nodiscard]] int argb_depth() const noexcept { return argb_depth_; }
    [[nodiscard]] bool compositor_active() const noexcept { return compositor_active_; }
    [[nodiscard]] int xfixes_event_base() const noexcept { return xfixes_event_base_; }
    [[nodiscard]] int xrandr_event_base() const noexcept { return xrandr_event_base_; }
    [[nodiscard]] Atom cm_atom() const noexcept { return cm_atom_; }
    [[nodiscard]] const MonitorRect& current_monitor() const noexcept { return current_monitor_; }

private:
    Display* dpy_{nullptr};
    Window canvas_win_{None};
    Visual* argb_visual_{nullptr};
    Colormap colormap_{None};
    int argb_depth_{32};
    Atom cm_atom_{None};
    bool compositor_active_{false};
    int xfixes_event_base_{0};
    int xrandr_event_base_{0};
    MonitorRect current_monitor_{};
    bool interactive_{false};
    bool has_input_hole_{false};
    MonitorRect input_hole_{};

    bool find_argb_visual();
    void apply_wm_hints();
    void apply_input_shape();
};

}  // namespace mint_ink
