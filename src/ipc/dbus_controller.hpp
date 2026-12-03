#pragma once

#include "core/types.hpp"

#include <gio/gio.h>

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
 * @brief Session D-Bus service (org.mint.InkToolbar) and multi-DE screensaver lock listener.
 */
class DBusController {
public:
    DBusController() = default;
    ~DBusController();

    DBusController(const DBusController&) = delete;
    DBusController& operator=(const DBusController&) = delete;

    /**
     * @brief Acquires org.mint.InkToolbar synchronously on Session Bus.
     * @return true if this process is the primary instance; false if another instance already owns the name.
     */
    bool init_and_acquire_single_instance(DBusHandlers handlers);
    void shutdown();

    void emit_timer_threshold(const std::string& threshold_type, int64_t display_ms);

    /**
     * @brief Notifies an already-running instance to raise/show its toolbar.
     */
    static void notify_existing_instance();

private:
    GDBusConnection* session_conn_{nullptr};
    GDBusConnection* system_conn_{nullptr};
    GDBusNodeInfo* introspection_{nullptr};
    guint owner_id_{0};
    guint reg_id_{0};
    guint screensaver_sub_cinnamon_{0};
    guint screensaver_sub_mate_{0};
    guint screensaver_sub_freedesktop_{0};
    guint logind_sub_{0};
    DBusHandlers handlers_;

    static void on_method_call(
        GDBusConnection* connection,
        const gchar* sender,
        const gchar* object_path,
        const gchar* interface_name,
        const gchar* method_name,
        GVariant* parameters,
        GDBusMethodInvocation* invocation,
        gpointer user_data);

    static void on_screensaver_signal(
        GDBusConnection* connection,
        const gchar* sender_name,
        const gchar* object_path,
        const gchar* interface_name,
        const gchar* signal_name,
        GVariant* parameters,
        gpointer user_data);

    void subscribe_screensavers();
};

}  // namespace mint_ink
