#pragma once

#include "platform/win32/win32_monitor.hpp"

#include <cairo/cairo.h>
#include "platform/win32/win32_types.hpp"

#include <functional>
#include <string>

namespace mint_ink {

/**
 * @brief Manages the native Win32 32-bit ARGB layered canvas window, DWM composition, and hit-test hole.
 */
class Win32OverlaySession {
public:
    using WindowMessageHook = std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT&)>;

    Win32OverlaySession() = default;
    ~Win32OverlaySession();

    Win32OverlaySession(const Win32OverlaySession&) = delete;
    Win32OverlaySession& operator=(const Win32OverlaySession&) = delete;

    [[nodiscard]] bool init(const MonitorRect& initial_monitor, std::string* error_out = nullptr);
    void shutdown();

    void set_interactive(bool interactive, const MonitorRect* toolbar_hole = nullptr);
    void reposition(const MonitorRect& monitor);
    void raise_window();
    void raise_external_window(HWND win);

    [[nodiscard]] MonitorRect window_root_rect(HWND win) const;
    // Posición del puntero en coordenadas de pantalla, esté sobre la ventana que esté.
    [[nodiscard]] bool query_pointer(int& x, int& y) const;

    [[nodiscard]] bool check_compositor_active() const;
    void refresh_compositor_state();

    /**
     * @brief Captures desktop pixels in the given monitor rectangle into a Cairo ARGB32 image surface.
     */
    [[nodiscard]] cairo_surface_t* capture_root_rect(const MonitorRect& rect) const;

    void set_message_hook(WindowMessageHook hook) { message_hook_ = std::move(hook); }

    [[nodiscard]] HWND canvas_window() const noexcept { return canvas_win_; }
    [[nodiscard]] bool compositor_active() const noexcept { return compositor_active_; }
    [[nodiscard]] const MonitorRect& current_monitor() const noexcept { return current_monitor_; }

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    HWND canvas_win_{nullptr};
    HINSTANCE hinstance_{nullptr};
    bool class_registered_{false};
    bool compositor_active_{true};
    MonitorRect current_monitor_{};
    bool interactive_{false};
    bool has_input_hole_{false};
    MonitorRect input_hole_{};
    WindowMessageHook message_hook_;
};

}  // namespace mint_ink