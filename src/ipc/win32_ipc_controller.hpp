#pragma once

#include "core/types.hpp"

#include "platform/win32/win32_types.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace mint_ink {

struct DBusHandlers {
    std::function<bool(ToolType)> set_tool;
    std::function<bool(BackdropMode)> set_backdrop;
    std::function<bool(const std::string&)> set_color;
    std::function<bool()> clear_canvas;
    std::function<bool()> undo;
    std::function<std::string(const std::string&, std::string& error_name, std::string& error_msg)> export_snapshot;
    std::function<bool()> timer_start;
    std::function<bool()> timer_pause;
    std::function<bool()> timer_reset;
    std::function<bool(TimerMode, uint32_t)> timer_configure;
    std::function<void(std::string& mode, std::string& status, int64_t& display_ms, bool& is_running)> get_timer_state;
    std::function<void()> raise_toolbar;
    std::function<void()> on_screen_locked;
};

/**
 * @brief Single-instance guard (Named Mutex + window message) and Windows session lock listener (WTS).
 */
class Win32IpcController {
public:
    Win32IpcController() = default;
    ~Win32IpcController();

    Win32IpcController(const Win32IpcController&) = delete;
    Win32IpcController& operator=(const Win32IpcController&) = delete;

    bool init_and_acquire_single_instance(DBusHandlers handlers);
    void attach_session_notifications(HWND target_hwnd);
    void shutdown();

    bool handle_window_message(UINT msg, WPARAM wparam, LPARAM lparam);
    void emit_timer_threshold(const std::string& threshold_type, int64_t display_ms);

    static void notify_existing_instance();

private:
    HANDLE instance_mutex_{nullptr};
    HWND target_hwnd_{nullptr};
    bool wts_registered_{false};
    UINT raise_msg_id_{0};
    DBusHandlers handlers_;
};

}  // namespace mint_ink