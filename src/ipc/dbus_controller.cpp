#include "ipc/dbus_controller.hpp"

#include <cstring>

namespace mint_ink {

namespace {

constexpr const char* kBusName = "org.mint.InkToolbar";
constexpr const char* kObjectPath = "/org/mint/InkToolbar/Controller";
constexpr const char* kInterfaceName = "org.mint.InkToolbar.Control1";

constexpr const char* kIntrospectionXml = R"XML(
<node>
  <interface name='org.mint.InkToolbar.Control1'>
    <method name='SetTool'>
      <arg type='s' name='tool_name' direction='in'/>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='SetBackdrop'>
      <arg type='s' name='backdrop' direction='in'/>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='SetColor'>
      <arg type='s' name='hex_color' direction='in'/>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='ClearCanvas'>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='Undo'>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='ExportSnapshot'>
      <arg type='s' name='file_path' direction='in'/>
      <arg type='s' name='saved_path' direction='out'/>
    </method>
    <method name='TimerStart'>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='TimerPause'>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='TimerReset'>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='TimerConfigure'>
      <arg type='s' name='mode' direction='in'/>
      <arg type='u' name='duration_sec' direction='in'/>
      <arg type='b' name='success' direction='out'/>
    </method>
    <method name='GetTimerState'>
      <arg type='s' name='mode' direction='out'/>
      <arg type='s' name='status' direction='out'/>
      <arg type='x' name='display_ms' direction='out'/>
      <arg type='b' name='is_running' direction='out'/>
    </method>
    <method name='RaiseToolbar'>
      <arg type='b' name='success' direction='out'/>
    </method>
    <signal name='TimerThresholdReached'>
      <arg type='s' name='threshold_type'/>
      <arg type='x' name='display_ms'/>
    </signal>
  </interface>
</node>
)XML";

}  // namespace

DBusController::~DBusController() {
    shutdown();
}

bool DBusController::init_and_acquire_single_instance(DBusHandlers handlers) {
    handlers_ = std::move(handlers);

    GError* err = nullptr;
    session_conn_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!session_conn_) {
        if (err) g_error_free(err);
        // If session bus is unavailable, allow app to run locally without IPC.
        return true;
    }

    // Synchronous RequestName for deterministic single-instance check at startup.
    GVariant* reply = g_dbus_connection_call_sync(
        session_conn_,
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "RequestName",
        g_variant_new("(su)", kBusName, 4u /* DBUS_NAME_FLAG_DO_NOT_QUEUE */),
        G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE,
        1000,
        nullptr,
        &err);

    if (reply) {
        guint32 req_result = 0;
        g_variant_get(reply, "(u)", &req_result);
        g_variant_unref(reply);
        // 1 = PRIMARY_OWNER, 4 = ALREADY_OWNER
        if (req_result != 1 && req_result != 4) {
            return false;
        }
    } else if (err) {
        g_error_free(err);
        err = nullptr;
    }

    introspection_ = g_dbus_node_info_new_for_xml(kIntrospectionXml, &err);
    if (!introspection_) {
        if (err) g_error_free(err);
        return true;
    }

    static const GDBusInterfaceVTable vtable = {
        on_method_call,
        nullptr,
        nullptr,
        {nullptr}
    };

    reg_id_ = g_dbus_connection_register_object(
        session_conn_,
        kObjectPath,
        introspection_->interfaces[0],
        &vtable,
        this,
        nullptr,
        &err);
    if (err) {
        g_error_free(err);
        err = nullptr;
    }

    subscribe_screensavers();
    return true;
}

void DBusController::shutdown() {
    if (session_conn_) {
        if (screensaver_sub_cinnamon_) {
            g_dbus_connection_signal_unsubscribe(session_conn_, screensaver_sub_cinnamon_);
            screensaver_sub_cinnamon_ = 0;
        }
        if (screensaver_sub_mate_) {
            g_dbus_connection_signal_unsubscribe(session_conn_, screensaver_sub_mate_);
            screensaver_sub_mate_ = 0;
        }
        if (screensaver_sub_freedesktop_) {
            g_dbus_connection_signal_unsubscribe(session_conn_, screensaver_sub_freedesktop_);
            screensaver_sub_freedesktop_ = 0;
        }
        if (reg_id_) {
            g_dbus_connection_unregister_object(session_conn_, reg_id_);
            reg_id_ = 0;
        }
        g_object_unref(session_conn_);
        session_conn_ = nullptr;
    }
    if (system_conn_) {
        if (logind_sub_) {
            g_dbus_connection_signal_unsubscribe(system_conn_, logind_sub_);
            logind_sub_ = 0;
        }
        g_object_unref(system_conn_);
        system_conn_ = nullptr;
    }
    if (introspection_) {
        g_dbus_node_info_unref(introspection_);
        introspection_ = nullptr;
    }
}

void DBusController::subscribe_screensavers() {
    if (!session_conn_) {
        return;
    }
    screensaver_sub_cinnamon_ = g_dbus_connection_signal_subscribe(
        session_conn_, nullptr, "org.cinnamon.ScreenSaver", "ActiveChanged",
        nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screensaver_signal, this, nullptr);
    screensaver_sub_mate_ = g_dbus_connection_signal_subscribe(
        session_conn_, nullptr, "org.mate.ScreenSaver", "ActiveChanged",
        nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screensaver_signal, this, nullptr);
    screensaver_sub_freedesktop_ = g_dbus_connection_signal_subscribe(
        session_conn_, nullptr, "org.freedesktop.ScreenSaver", "ActiveChanged",
        nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screensaver_signal, this, nullptr);

    GError* err = nullptr;
    system_conn_ = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &err);
    if (system_conn_) {
        logind_sub_ = g_dbus_connection_signal_subscribe(
            system_conn_, "org.freedesktop.login1", "org.freedesktop.login1.Session", "Lock",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screensaver_signal, this, nullptr);
    } else if (err) {
        g_error_free(err);
    }
}

void DBusController::on_screensaver_signal(GDBusConnection*,
                                           const gchar*,
                                           const gchar*,
                                           const gchar*,
                                           const gchar* signal_name,
                                           GVariant* parameters,
                                           gpointer user_data) {
    auto* self = static_cast<DBusController*>(user_data);
    if (!self || !self->handlers_.on_screen_locked) {
        return;
    }
    if (std::strcmp(signal_name, "Lock") == 0) {
        self->handlers_.on_screen_locked();
        return;
    }
    if (parameters && g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)"))) {
        gboolean active = FALSE;
        g_variant_get(parameters, "(b)", &active);
        if (active) {
            self->handlers_.on_screen_locked();
        }
    }
}

void DBusController::emit_timer_threshold(const std::string& threshold_type, int64_t display_ms) {
    if (!session_conn_) {
        return;
    }
    GError* err = nullptr;
    g_dbus_connection_emit_signal(
        session_conn_,
        nullptr,
        kObjectPath,
        kInterfaceName,
        "TimerThresholdReached",
        g_variant_new("(sx)", threshold_type.c_str(), static_cast<gint64>(display_ms)),
        &err);
    if (err) {
        g_error_free(err);
    }
}

void DBusController::notify_existing_instance() {
    GError* err = nullptr;
    GDBusConnection* conn = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!conn) {
        if (err) g_error_free(err);
        return;
    }
    GVariant* res = g_dbus_connection_call_sync(
        conn, kBusName, kObjectPath, kInterfaceName, "RaiseToolbar",
        nullptr, G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &err);
    if (res) {
        g_variant_unref(res);
    } else if (err) {
        g_error_free(err);
    }
    g_object_unref(conn);
}

void DBusController::on_method_call(GDBusConnection*,
                                    const gchar*,
                                    const gchar*,
                                    const gchar*,
                                    const gchar* method_name,
                                    GVariant* parameters,
                                    GDBusMethodInvocation* invocation,
                                    gpointer user_data) {
    auto* self = static_cast<DBusController*>(user_data);
    const auto& h = self->handlers_;

    if (std::strcmp(method_name, "SetTool") == 0) {
        const gchar* raw = nullptr;
        g_variant_get(parameters, "(&s)", &raw);
        auto tool = tool_from_string(raw ? raw : "");
        if (!tool.has_value()) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.mint.InkToolbar.Error.InvalidArgument", "Unknown tool name");
            return;
        }
        const gboolean ok = h.set_tool && h.set_tool(*tool) ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "SetBackdrop") == 0) {
        const gchar* raw = nullptr;
        g_variant_get(parameters, "(&s)", &raw);
        auto mode = backdrop_from_string(raw ? raw : "");
        if (!mode.has_value()) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.mint.InkToolbar.Error.InvalidArgument", "Unknown backdrop mode");
            return;
        }
        const gboolean ok = h.set_backdrop && h.set_backdrop(*mode) ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "SetColor") == 0) {
        const gchar* raw = nullptr;
        g_variant_get(parameters, "(&s)", &raw);
        const std::string hex = raw ? raw : "";
        if (!is_valid_hex_color(hex)) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.mint.InkToolbar.Error.InvalidArgument", "Invalid hex color");
            return;
        }
        const gboolean ok = h.set_color && h.set_color(hex) ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "ClearCanvas") == 0) {
        const gboolean ok = h.clear_canvas && h.clear_canvas() ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "Undo") == 0) {
        const gboolean ok = h.undo && h.undo() ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "ExportSnapshot") == 0) {
        const gchar* raw = nullptr;
        g_variant_get(parameters, "(&s)", &raw);
        std::string err_name;
        std::string err_msg;
        const std::string saved = h.export_snapshot
                                      ? h.export_snapshot(raw ? raw : "", err_name, err_msg)
                                      : std::string{};
        if (!err_name.empty()) {
            g_dbus_method_invocation_return_dbus_error(invocation, err_name.c_str(), err_msg.c_str());
            return;
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(s)", saved.c_str()));
    } else if (std::strcmp(method_name, "TimerStart") == 0) {
        const gboolean ok = h.timer_start && h.timer_start() ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "TimerPause") == 0) {
        const gboolean ok = h.timer_pause && h.timer_pause() ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "TimerReset") == 0) {
        const gboolean ok = h.timer_reset && h.timer_reset() ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "TimerConfigure") == 0) {
        const gchar* raw_mode = nullptr;
        guint32 duration_sec = 0;
        g_variant_get(parameters, "(&su)", &raw_mode, &duration_sec);
        auto mode = timer_mode_from_string(raw_mode ? raw_mode : "");
        if (!mode.has_value() ||
            (*mode == TimerMode::COUNTDOWN && (duration_sec < 10 || duration_sec > 86400))) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.mint.InkToolbar.Error.InvalidArgument",
                "Invalid timer mode or duration_sec out of [10, 86400]");
            return;
        }
        const gboolean ok = h.timer_configure && h.timer_configure(*mode, duration_sec) ? TRUE : FALSE;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", ok));
    } else if (std::strcmp(method_name, "GetTimerState") == 0) {
        std::string mode;
        std::string status;
        int64_t display_ms = 0;
        bool running = false;
        if (h.get_timer_state) {
            h.get_timer_state(mode, status, display_ms, running);
        }
        g_dbus_method_invocation_return_value(
            invocation,
            g_variant_new("(ssxb)", mode.c_str(), status.c_str(),
                          static_cast<gint64>(display_ms), running ? TRUE : FALSE));
    } else if (std::strcmp(method_name, "RaiseToolbar") == 0) {
        if (h.raise_toolbar) {
            h.raise_toolbar();
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", TRUE));
    }
}

}  // namespace mint_ink
