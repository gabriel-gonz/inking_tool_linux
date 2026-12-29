#include "ui/floating_toolbar.hpp"


#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <gdk/gdkwin32.h>
#else
#include <gdk/gdkx.h>
#endif

namespace mint_ink {

namespace {

struct DeferredAction {
    std::function<void()> callback;
};

gboolean run_deferred_action(gpointer data) {
    auto* action = static_cast<DeferredAction*>(data);
    if (action->callback) {
        action->callback();
    }
    delete action;
    return G_SOURCE_REMOVE;
}

// El menú contextual todavía conserva el grab de entrada cuando se emite
// "activate"; esperamos a que se cierre para que la combinación llegue a la
// aplicación que tenía el foco.
void run_after_menu_closes(std::function<void()> callback) {
    auto* action = new DeferredAction{std::move(callback)};
    g_timeout_add(80, run_deferred_action, action);
}

void avoid_activation(GtkWidget* widget) {
#ifdef _WIN32
    if (!widget || !gtk_widget_get_realized(widget)) {
        return;
    }
    GdkWindow* gdk_window = gtk_widget_get_window(widget);
    if (!gdk_window) {
        return;
    }
    if (HWND hwnd = static_cast<HWND>(gdk_win32_window_get_handle(gdk_window))) {
        LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex_style | WS_EX_NOACTIVATE);
    }
#else
    (void)widget;
#endif
}

std::filesystem::path assets_dir() {
    static const std::filesystem::path dir = [] {
        std::vector<std::filesystem::path> bases;

        if (const char* env = std::getenv("MINT_INK_ASSET_DIR")) {
            if (*env != '\0') {
                std::error_code ec;
                const std::filesystem::path env_dir(env);
                if (std::filesystem::is_directory(env_dir, ec)) {
                    return env_dir;
                }
            }
        }

        std::error_code ec;
#ifdef _WIN32
        wchar_t exe_buf[MAX_PATH]{};
        const DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            bases.emplace_back(std::filesystem::path(exe_buf).parent_path());
        }
#else
        const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
        if (!ec) {
            bases.emplace_back(exe.parent_path());
        }
#endif

        std::vector<std::filesystem::path> candidates;
        for (const auto& base : bases) {
            candidates.push_back(base / "assets");
            candidates.push_back(base / ".." / "share" / "mint-ink-toolbar" / "assets");
        }

#ifdef MINT_INK_ASSET_DIR
        candidates.emplace_back(MINT_INK_ASSET_DIR);
#endif

        const auto cwd = std::filesystem::current_path(ec);
        if (!ec) {
            candidates.push_back(cwd / "assets");
        }

        for (const auto& candidate : candidates) {
            std::error_code check_ec;
            if (std::filesystem::is_directory(candidate, check_ec)) {
                return candidate;
            }
        }
        return std::filesystem::path{};
    }();
    return dir;
}

std::filesystem::path icons_dir() {
    static const std::filesystem::path dir = [] {
        const auto base = assets_dir();
        std::error_code ec;
        const auto sub = base / "icons";
        if (std::filesystem::is_directory(sub, ec)) {
            return sub;
        }
        // Compatibilidad: si MINT_INK_ASSET_DIR apunta directamente a una
        // carpeta con los PNG, se usa tal cual.
        return base;
    }();
    return dir;
}

GdkPixbuf* load_icon(const char* file_name, int size) {
    static std::unordered_map<std::string, GdkPixbuf*> cache;
    const std::string key = std::string(file_name) + "@" + std::to_string(size);
    if (const auto it = cache.find(key); it != cache.end()) {
        return it->second;
    }

    const std::filesystem::path path = icons_dir() / file_name;
    GError* error = nullptr;
    GdkPixbuf* pixbuf = gdk_pixbuf_new_from_file_at_scale(
        path.string().c_str(), size, size, TRUE, &error);
    if (!pixbuf) {
        std::fprintf(stderr, "Mint Ink: no se pudo cargar el icono '%s': %s\n",
                     path.string().c_str(), error ? error->message : "desconocido");
        if (error) {
            g_error_free(error);
        }
        return nullptr;
    }

    // La caché conserva la referencia durante toda la vida de la aplicación.
    cache.emplace(key, pixbuf);
    return pixbuf;
}

constexpr const char* kStaticPopupCss = R"CSS(
window.mint-popup {
    background-color: #232629;
    border: 1px solid #3d4247;
    border-radius: 10px;
}
.timer-config button {
    background: #31363b;
    color: #eff0f1;
    border: 1px solid #454a50;
    border-radius: 6px;
    padding: 8px 12px;
    min-height: 34px;
    font-size: 15px;
}
.timer-config button:hover {
    background: #42484f;
}
.timer-config button:checked {
    background: #2563eb;
    border-color: #60a5fa;
    color: #ffffff;
}
.timer-config label {
    color: #eff0f1;
    font-size: 15px;
    font-weight: bold;
}
.timer-config spinbutton {
    min-height: 36px;
    font-size: 17px;
}
.timer-config spinbutton entry {
    font-size: 17px;
}
window.mint-timer-hud {
    background-color: #181a1c;
    border: 2px solid #3d4247;
    border-radius: 16px;
}
label.big-timer {
    color: #f8fafc;
    font-family: monospace;
    font-weight: bold;
    font-size: 64px;
    padding: 8px 24px;
    min-width: 400px;
}
label.big-timer.timer-warning {
    color: #f59e0b;
}
label.big-timer.timer-overtime {
    color: #ef4444;
}
)CSS";

void set_class(GtkWidget* w, const char* cls, bool enabled) {
    if (!w) return;
    GtkStyleContext* ctx = gtk_widget_get_style_context(w);
    if (enabled) {
        gtk_style_context_add_class(ctx, cls);
    } else {
        gtk_style_context_remove_class(ctx, cls);
    }
}

}  // namespace

void FloatingToolbar::apply_css() {
    if (!css_provider_) {
        css_provider_ = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(
            gdk_screen_get_default(),
            GTK_STYLE_PROVIDER(css_provider_),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    apply_responsive_css(layout_metrics_);
}

void FloatingToolbar::apply_responsive_css(const ToolbarLayoutMetrics& m) {
    if (!css_provider_) {
        return;
    }
    char dyn[2048]{};
    std::snprintf(
        dyn, sizeof(dyn),
        "window.mint-toolbar {\n"
        "    background-color: #232629;\n"
        "    border: 1px solid #3d4247;\n"
        "    border-radius: %dpx;\n"
        "}\n"
        "button.tool-btn {\n"
        "    background: #31363b;\n"
        "    color: #eff0f1;\n"
        "    border: 1px solid #454a50;\n"
        "    border-radius: %dpx;\n"
        "    padding: %dpx %dpx;\n"
        "    min-width: %dpx;\n"
        "    min-height: %dpx;\n"
        "    font-size: %dpx;\n"
        "}\n"
        "button.tool-btn:hover {\n"
        "    background: #42484f;\n"
        "}\n"
        "button.tool-btn.active-tool {\n"
        "    background: #2563eb;\n"
        "    border-color: #60a5fa;\n"
        "    color: #ffffff;\n"
        "}\n"
        "button.close-btn {\n"
        "    background: #7f1d1d;\n"
        "    color: #ffffff;\n"
        "    border: 1px solid #991b1b;\n"
        "    border-radius: %dpx;\n"
        "    padding: %dpx %dpx;\n"
        "    min-width: %dpx;\n"
        "    min-height: %dpx;\n"
        "}\n"
        "button.timer-display {\n"
        "    background: #181a1c;\n"
        "    color: #f8fafc;\n"
        "    border: 1px solid #3f3f46;\n"
        "    border-radius: %dpx;\n"
        "    padding: %dpx %dpx;\n"
        "    font-family: monospace;\n"
        "    font-weight: bold;\n"
        "    font-size: %dpx;\n"
        "}\n"
        "button.timer-display.timer-warning {\n"
        "    color: #f59e0b;\n"
        "    border-color: #f59e0b;\n"
        "}\n"
        "button.timer-display.timer-overtime {\n"
        "    color: #ef4444;\n"
        "    border-color: #ef4444;\n"
        "    background: #3b0d0d;\n"
        "}\n"
        "label.grip-lbl {\n"
        "    background: #181a1c;\n"
        "    color: #9ca3af;\n"
        "    border-radius: %dpx;\n"
        "    padding: %dpx %dpx;\n"
        "    font-size: %dpx;\n"
        "    font-weight: bold;\n"
        "}\n",
        m.border_radius,
        m.btn_radius, m.pad_v, m.pad_h, m.btn_min_px, m.btn_min_px, m.btn_font_px,
        m.btn_radius, m.pad_v, m.pad_h, m.btn_min_px, m.btn_min_px,
        m.btn_radius, m.timer_pad_v, m.timer_pad_h, m.timer_font_px,
        m.btn_radius, m.grip_pad_v, m.grip_pad_h, m.btn_font_px);

    std::string full_css(dyn);
    full_css += kStaticPopupCss;
    gtk_css_provider_load_from_data(css_provider_, full_css.c_str(), -1, nullptr);
}

GdkRectangle FloatingToolbar::monitor_geometry_for_point(int x, int y) const {
    GdkRectangle geom{0, 0, 1920, 1080};
    GdkDisplay* display = window_ ? gtk_widget_get_display(window_) : gdk_display_get_default();
    if (!display) {
        return geom;
    }
    GdkMonitor* monitor = gdk_display_get_monitor_at_point(display, x, y);
    if (!monitor && gdk_display_get_n_monitors(display) > 0) {
        monitor = gdk_display_get_primary_monitor(display);
        if (!monitor) {
            monitor = gdk_display_get_monitor(display, 0);
        }
    }
    if (monitor) {
        gdk_monitor_get_geometry(monitor, &geom);
    }
    return geom;
}

GdkRectangle FloatingToolbar::current_monitor_geometry() const {
    if (!window_) {
        return monitor_geometry_for_point(0, 0);
    }
    int x = 0;
    int y = 0;
    gtk_window_get_position(GTK_WINDOW(window_), &x, &y);
    int w = 0;
    int h = 0;
    gtk_window_get_size(GTK_WINDOW(window_), &w, &h);
    return monitor_geometry_for_point(x + w / 2, y + h / 2);
}

void FloatingToolbar::init(const AppConfig& cfg, ToolbarCallbacks callbacks) {
    callbacks_ = std::move(callbacks);
    orientation_ = cfg.ui.orientation;
    collapsed_ = cfg.ui.collapsed;
    timer_visible_ = cfg.timer.visible_in_toolbar;
    current_timer_mode_ = cfg.timer.default_mode;
    current_countdown_sec_ = cfg.timer.default_countdown_sec;
    current_color_ = cfg.tools.palette.empty() ? "#FF0000" : cfg.tools.palette.front();

    last_monitor_geom_ = monitor_geometry_for_point(cfg.ui.toolbar_x, cfg.ui.toolbar_y);
    layout_metrics_ = compute_toolbar_layout(
        last_monitor_geom_.width, last_monitor_geom_.height, orientation_, timer_visible_, collapsed_,
        presentation_button_available_);
    apply_css();

    window_ = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window_), "Mint Ink Toolbar");
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_keep_above(GTK_WINDOW(window_), TRUE);
    gtk_window_stick(GTK_WINDOW(window_));
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(window_), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(window_), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(window_), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_accept_focus(GTK_WINDOW(window_), FALSE);
#ifdef _WIN32
    // En Win32, accept_focus(false) sólo hace que WM_MOUSEACTIVATE devuelva
    // MA_NOACTIVATE; al mostrarse o al hacer clic la barra todavía puede
    // desactivar la ventana en primer plano. Si eso pasa, SendInput (PgUp/PgDn)
    // se pierde y los botones de diapositiva dejan de funcionar.
    // focus_on_map evita el robo de foco al mapear la ventana; WS_EX_NOACTIVATE
    // (aplicado tras realize) lo evita también en cada clic.
    gtk_window_set_focus_on_map(GTK_WINDOW(window_), FALSE);
#endif
    gtk_window_set_resizable(GTK_WINDOW(window_), FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(window_), "mint-toolbar");

    gtk_window_move(GTK_WINDOW(window_), cfg.ui.toolbar_x, cfg.ui.toolbar_y);

    if (GdkScreen* screen = gtk_widget_get_screen(window_)) {
        auto on_screen_signal = G_CALLBACK(+[](GdkScreen*, gpointer data) {
            static_cast<FloatingToolbar*>(data)->handle_screen_changed();
        });
        screen_size_changed_id_ = g_signal_connect(screen, "size-changed", on_screen_signal, this);
        screen_monitors_changed_id_ = g_signal_connect(screen, "monitors-changed", on_screen_signal, this);
    }

    g_signal_connect(window_, "destroy", G_CALLBACK(+[](GtkWidget* w, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        if (GdkScreen* screen = gtk_widget_get_screen(w)) {
            if (self->screen_size_changed_id_ != 0) {
                g_signal_handler_disconnect(screen, self->screen_size_changed_id_);
                self->screen_size_changed_id_ = 0;
            }
            if (self->screen_monitors_changed_id_ != 0) {
                g_signal_handler_disconnect(screen, self->screen_monitors_changed_id_);
                self->screen_monitors_changed_id_ = 0;
            }
        }
        if (self->css_provider_) {
            g_object_unref(self->css_provider_);
            self->css_provider_ = nullptr;
        }
        if (self->callbacks_.on_destroyed) self->callbacks_.on_destroyed();
    }), this);

    rebuild_ui();

    gtk_widget_realize(window_);
    if (GdkWindow* gdk_win = gtk_widget_get_window(window_)) {
        gdk_window_set_override_redirect(gdk_win, TRUE);
#ifdef _WIN32
        // WS_EX_NOACTIVATE es imprescindible en Windows: sin él la barra no
        // aparece activa pero la app en primer plano (la presentación) pierde
        // el foco, y SendInput inyecta las teclas en una ventana sin foco.
        if (HWND hwnd = static_cast<HWND>(gdk_win32_window_get_handle(gdk_win))) {
            LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex_style | WS_EX_NOACTIVATE);
        }
#endif
    }
    clamp_to_monitor(cfg.ui.toolbar_x, cfg.ui.toolbar_y);
}

void FloatingToolbar::clamp_to_monitor(int target_x, int target_y) {
    if (!window_) return;
    GtkRequisition nat{};
    gtk_widget_get_preferred_size(window_, nullptr, &nat);
    int w = nat.width;
    int h = nat.height;
    if (w <= 1 || h <= 1) {
        gtk_window_get_size(GTK_WINDOW(window_), &w, &h);
    }

    GdkDisplay* display = gtk_widget_get_display(window_);
    GdkMonitor* monitor = display
        ? gdk_display_get_monitor_at_point(display, target_x + w / 2, target_y + h / 2)
        : nullptr;
    if (!monitor && display && gdk_display_get_n_monitors(display) > 0) {
        monitor = gdk_display_get_primary_monitor(display);
        if (!monitor) {
            monitor = gdk_display_get_monitor(display, 0);
        }
    }

    if (monitor) {
        GdkRectangle geom{};
        gdk_monitor_get_geometry(monitor, &geom);
        const int max_x = geom.x + std::max(0, geom.width - w);
        const int max_y = geom.y + std::max(0, geom.height - h);
        target_x = std::clamp(target_x, geom.x, max_x);
        target_y = std::clamp(target_y, geom.y, max_y);
    } else {
        target_x = std::max(0, target_x);
        target_y = std::max(0, target_y);
    }

    gtk_window_move(GTK_WINDOW(window_), target_x, target_y);
}

void FloatingToolbar::clamp_current_position() {
    if (!window_) return;
    int x = 0;
    int y = 0;
    gtk_window_get_position(GTK_WINDOW(window_), &x, &y);
    clamp_to_monitor(x, y);
}

GtkWidget* FloatingToolbar::make_btn(const char* label, const char* tooltip, GCallback cb, gpointer data) {
    GtkWidget* btn = gtk_button_new_with_label(label);
    gtk_widget_set_can_focus(btn, FALSE);
    gtk_widget_set_tooltip_text(btn, tooltip);
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), "tool-btn");
    g_signal_connect(btn, "clicked", cb, data);
    return btn;
}

GtkWidget* FloatingToolbar::make_icon_btn(const char* icon_file,
                                          const char* fallback_label,
                                          const char* tooltip,
                                          GCallback cb,
                                          gpointer data,
                                          const char* css_class) {
    GtkWidget* btn = gtk_button_new();
    gtk_widget_set_can_focus(btn, FALSE);
    gtk_widget_set_tooltip_text(btn, tooltip);
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), css_class);

    if (GdkPixbuf* pixbuf = load_icon(icon_file, layout_metrics_.icon_px)) {
        gtk_button_set_image(GTK_BUTTON(btn), gtk_image_new_from_pixbuf(pixbuf));
        gtk_button_set_always_show_image(GTK_BUTTON(btn), TRUE);
    } else if (fallback_label && *fallback_label) {
        gtk_button_set_label(GTK_BUTTON(btn), fallback_label);
    }

    g_signal_connect(btn, "clicked", cb, data);
    return btn;
}

void FloatingToolbar::rebuild_ui() {
    const GdkRectangle mon = current_monitor_geometry();
    last_monitor_geom_ = mon;
    const ToolbarLayoutMetrics metrics = compute_toolbar_layout(
        mon.width, mon.height, orientation_, timer_visible_, collapsed_, presentation_button_available_);
    rebuild_ui_with_metrics(metrics, mon, true);
}

void FloatingToolbar::rebuild_ui_with_metrics(const ToolbarLayoutMetrics& metrics,
                                              const GdkRectangle& monitor_geom,
                                              bool allow_overflow_retry) {
    layout_metrics_ = metrics;
    apply_responsive_css(layout_metrics_);

    timer_popover_.reset();
    color_popup_.destroy();
    color_chooser_ = nullptr;
    if (container_) {
        gtk_container_remove(GTK_CONTAINER(window_), container_);
        container_ = nullptr;
    }
    btn_start_presentation_ = nullptr;

    const GtkOrientation gtk_ori =
        (orientation_ == Orientation::VERTICAL) ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL;
    const GtkOrientation cross_ori =
        (orientation_ == Orientation::VERTICAL) ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL;

    if (collapsed_ || layout_metrics_.lanes <= 1) {
        container_ = gtk_box_new(gtk_ori, layout_metrics_.spacing);
    } else {
        container_ = gtk_box_new(cross_ori, layout_metrics_.spacing);
    }
    gtk_container_set_border_width(GTK_CONTAINER(container_), layout_metrics_.border_width);

    // Grip event box for dragging & double-click collapse
    GtkWidget* grip_box = gtk_event_box_new();
    GtkWidget* grip_lbl = gtk_label_new("⠿");
    gtk_style_context_add_class(gtk_widget_get_style_context(grip_lbl), "grip-lbl");
    gtk_widget_set_tooltip_text(grip_box, "Arrastrar (doble clic para colapsar)");
    gtk_container_add(GTK_CONTAINER(grip_box), grip_lbl);
    gtk_widget_add_events(grip_box, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);

    g_signal_connect(grip_box, "button-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* ev, gpointer data) -> gboolean {
        auto* self = static_cast<FloatingToolbar*>(data);
        if (ev->type == GDK_2BUTTON_PRESS && ev->button == 1) {
            self->collapsed_ = !self->collapsed_;
            self->rebuild_ui();
            if (self->callbacks_.on_collapsed_changed) {
                self->callbacks_.on_collapsed_changed(self->collapsed_);
            }
            return TRUE;
        }
        if (ev->button == 1) {
            self->dragging_ = true;
            self->drag_start_root_x_ = ev->x_root;
            self->drag_start_root_y_ = ev->y_root;
            gtk_window_get_position(GTK_WINDOW(self->window_), &self->win_start_x_, &self->win_start_y_);
        }
        return TRUE;
    }), this);

    g_signal_connect(grip_box, "motion-notify-event", G_CALLBACK(+[](GtkWidget*, GdkEventMotion* ev, gpointer data) -> gboolean {
        auto* self = static_cast<FloatingToolbar*>(data);
        if (self->dragging_) {
            const int nx = self->win_start_x_ + static_cast<int>(ev->x_root - self->drag_start_root_x_);
            const int ny = self->win_start_y_ + static_cast<int>(ev->y_root - self->drag_start_root_y_);
            self->clamp_to_monitor(nx, ny);
        }
        return TRUE;
    }), this);

    auto on_grip_release = +[](GtkWidget*, GdkEventButton*, gpointer data) -> gboolean {
        auto* self = static_cast<FloatingToolbar*>(data);
        if (self->dragging_) {
            self->dragging_ = false;
            const GdkRectangle mon = self->current_monitor_geometry();
            if (mon.width != self->last_monitor_geom_.width ||
                mon.height != self->last_monitor_geom_.height) {
                self->rebuild_ui();
            }
            int x = 0;
            int y = 0;
            int cx = 0;
            int cy = 0;
            gtk_window_get_position(GTK_WINDOW(self->window_), &x, &y);
            self->center_position(cx, cy);
            if (self->callbacks_.on_moved) {
                self->callbacks_.on_moved(x, y, cx, cy);
            }
        }
        return TRUE;
    };
    g_signal_connect(grip_box, "button-release-event", G_CALLBACK(on_grip_release), this);

    if (collapsed_) {
        gtk_box_pack_start(GTK_BOX(container_), grip_box, FALSE, FALSE, 0);
    }

    if (!collapsed_) {
        btn_passthrough_ = make_icon_btn("normal-pointer.png", "↖", "Puntero normal (Ctrl+Alt+P)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_tool_selected) self->callbacks_.on_tool_selected(ToolType::PASSTHROUGH);
        }), this);
        btn_laser_ = make_icon_btn("laser.png", "◉", "Puntero Láser (Ctrl+L). Clic derecho: resaltador de cursor", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_tool_selected) self->callbacks_.on_tool_selected(ToolType::LASER);
        }), this);
        g_signal_connect(btn_laser_, "button-press-event", G_CALLBACK(+[](GtkWidget* widget, GdkEventButton* ev, gpointer d) -> gboolean {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (ev->type == GDK_BUTTON_PRESS && ev->button == GDK_BUTTON_SECONDARY) {
                self->open_pointer_menu(widget, ev);
                return TRUE;
            }
            return FALSE;
        }), this);
        btn_pen_ = make_icon_btn("icon-pencil.png", "✎", "Pluma (Ctrl+P)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_tool_selected) self->callbacks_.on_tool_selected(ToolType::PEN);
        }), this);
        btn_highlighter_ = make_icon_btn("highlighter.png", "🖍", "Marcador fluorescente (Ctrl+I)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_tool_selected) self->callbacks_.on_tool_selected(ToolType::HIGHLIGHTER);
        }), this);
        btn_eraser_ = make_icon_btn("eraser.png", "⌫", "Borrador por trazo (Ctrl+E)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_tool_selected) self->callbacks_.on_tool_selected(ToolType::ERASER_STROKE);
        }), this);

        btn_color_ = make_icon_btn("palette.png", "🎨", "Color de tinta", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (!self->color_chooser_) return;
            GdkRGBA rgba{};
            if (gdk_rgba_parse(&rgba, self->current_color_.c_str())) {
                gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(self->color_chooser_), &rgba);
            }
            gtk_window_set_accept_focus(GTK_WINDOW(self->window_), TRUE);
            self->color_popup_.open(self->btn_color_, self->orientation_ == Orientation::VERTICAL);
        }), this);
        build_color_popover();

        GtkWidget* btn_undo = make_icon_btn("icon-undo.png", "↶", "Deshacer (Ctrl+Z)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_undo) self->callbacks_.on_undo();
        }), this);
        GtkWidget* btn_redo = make_icon_btn("icon-redo.png", "↷", "Rehacer (Ctrl+Y)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_redo) self->callbacks_.on_redo();
        }), this);
        GtkWidget* btn_clear = make_icon_btn("icon-clean-canvas.png", "🗑", "Limpiar lienzo (E)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_clear) self->callbacks_.on_clear();
        }), this);

        btn_black_ = make_btn("⬛", "Pizarra negra", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            const BackdropMode next =
                (self->current_backdrop_ == BackdropMode::BLACK) ? BackdropMode::TRANSPARENT : BackdropMode::BLACK;
            if (self->callbacks_.on_backdrop_toggled) self->callbacks_.on_backdrop_toggled(next);
        }), this);
        btn_white_ = make_btn("⬜", "Pizarra blanca", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            const BackdropMode next =
                (self->current_backdrop_ == BackdropMode::WHITE) ? BackdropMode::TRANSPARENT : BackdropMode::WHITE;
            if (self->callbacks_.on_backdrop_toggled) self->callbacks_.on_backdrop_toggled(next);
        }), this);

        GtkWidget* btn_prev = make_icon_btn("icon-back-slide.png", "◀", "Diapositiva anterior (PgUp)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_prev_slide) self->callbacks_.on_prev_slide();
        }), this);
        GtkWidget* btn_next = make_icon_btn("icon-next-slide.png", "▶", "Diapositiva siguiente (PgDn)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_next_slide) self->callbacks_.on_next_slide();
        }), this);
        btn_new_page_ = make_icon_btn("icon-new-page.png", "＋", "Nueva diapositiva o página según la aplicación activa. Clic derecho: más opciones", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_new_default) self->callbacks_.on_new_default();
        }), this);
        g_signal_connect(btn_new_page_, "button-press-event", G_CALLBACK(+[](GtkWidget* widget, GdkEventButton* ev, gpointer d) -> gboolean {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (ev->type == GDK_BUTTON_PRESS && ev->button == GDK_BUTTON_SECONDARY) {
                self->open_new_page_menu(widget, ev);
                return TRUE;
            }
            return FALSE;
        }), this);
        GtkWidget* btn_snap = make_icon_btn("icon-capture.png", "📷", "Guardar captura en Imágenes y copiar al portapapeles", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_snapshot) self->callbacks_.on_snapshot();
        }), this);
        if (presentation_button_available_) {
            btn_start_presentation_ = make_icon_btn("icon-presentation.png", "▶", "Iniciar presentación (F5; Ctrl+F5 en OnlyOffice). Clic derecho: desde la diapositiva actual (Shift+F5)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                auto* self = static_cast<FloatingToolbar*>(d);
                if (self->callbacks_.on_start_presentation) self->callbacks_.on_start_presentation(false);
            }), this);
            g_signal_connect(btn_start_presentation_, "button-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* ev, gpointer d) -> gboolean {
                auto* self = static_cast<FloatingToolbar*>(d);
                if (ev->type == GDK_BUTTON_PRESS && ev->button == GDK_BUTTON_SECONDARY) {
                    if (self->callbacks_.on_start_presentation) self->callbacks_.on_start_presentation(true);
                    return TRUE;
                }
                return FALSE;
            }), this);
        }
        btn_save_presentation_ = make_btn("💾", "Guardar trazos en el documento (.pdf/.pptx) detectado. Clic derecho: ajustar página", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_save_presentation) self->callbacks_.on_save_presentation();
        }), this);
        g_signal_connect(btn_save_presentation_, "button-press-event", G_CALLBACK(+[](GtkWidget* widget, GdkEventButton* ev, gpointer d) -> gboolean {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (ev->type == GDK_BUTTON_PRESS && ev->button == GDK_BUTTON_SECONDARY) {
                self->open_presentation_menu(widget, ev);
                return TRUE;
            }
            return FALSE;
        }), this);

        // Timer controls
        timer_box_ = gtk_box_new(gtk_ori, layout_metrics_.timer_spacing);
        btn_timer_display_ = gtk_button_new_with_label("00:00:00");
        gtk_widget_set_can_focus(btn_timer_display_, FALSE);
        gtk_widget_set_tooltip_text(btn_timer_display_, "Clic para configurar modo/duración del cronómetro");
        gtk_style_context_add_class(gtk_widget_get_style_context(btn_timer_display_), "timer-display");
        g_signal_connect(btn_timer_display_, "clicked", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_timer_config_visibility) {
                self->callbacks_.on_timer_config_visibility(true);
            }
            gtk_window_set_accept_focus(GTK_WINDOW(self->window_), TRUE);
            self->timer_popover_.show(self->current_timer_mode_, self->current_countdown_sec_);
        }), this);

        timer_popover_.init(btn_timer_display_, [this](TimerMode m, uint32_t sec) {
            current_timer_mode_ = m;
            current_countdown_sec_ = sec;
            if (callbacks_.on_timer_configured) {
                callbacks_.on_timer_configured(m, sec);
            }
        }, [this] {
            if (window_) {
                gtk_window_set_accept_focus(GTK_WINDOW(window_), FALSE);
            }
            if (callbacks_.on_timer_config_visibility) {
                callbacks_.on_timer_config_visibility(false);
            }
        });

        btn_timer_play_ = make_icon_btn("icon-play-timer.png", "▶", "Iniciar/Pausar cronómetro (Ctrl+Alt+T)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_timer_toggle_start_pause) self->callbacks_.on_timer_toggle_start_pause();
        }), this);
        GtkWidget* btn_timer_reset = make_icon_btn("icon-reset-timer.png", "↺", "Reiniciar cronómetro (Ctrl+Alt+R)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_timer_reset) self->callbacks_.on_timer_reset();
        }), this);

        gtk_box_pack_start(GTK_BOX(timer_box_), btn_timer_display_, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(timer_box_), btn_timer_play_, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(timer_box_), btn_timer_reset, FALSE, FALSE, 0);

        btn_timer_eye_ = make_icon_btn("icon-timer.png", "⏱", "Mostrar/Ocultar cronómetro", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            self->timer_visible_ = !self->timer_visible_;
            const GdkRectangle mon = self->current_monitor_geometry();
            const ToolbarLayoutMetrics next_metrics = compute_toolbar_layout(
                mon.width, mon.height, self->orientation_, self->timer_visible_, self->collapsed_,
                self->presentation_button_available_);
            if (next_metrics != self->layout_metrics_) {
                self->rebuild_ui();
            } else {
                gtk_widget_set_visible(self->timer_box_, self->timer_visible_ ? TRUE : FALSE);
                gtk_window_resize(GTK_WINDOW(self->window_), 1, 1);
                self->clamp_current_position();
            }
            if (self->callbacks_.on_timer_visibility_changed) {
                self->callbacks_.on_timer_visibility_changed(self->timer_visible_);
            }
        }), this);

        GtkWidget* btn_rotate = make_icon_btn("icon-rotate.png", "↻", "Rotar barra (H/V)", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            self->orientation_ = (self->orientation_ == Orientation::HORIZONTAL)
                                     ? Orientation::VERTICAL
                                     : Orientation::HORIZONTAL;
            self->rebuild_ui();
            if (self->callbacks_.on_orientation_changed) {
                self->callbacks_.on_orientation_changed(self->orientation_);
            }
        }), this);

        GtkWidget* btn_close = make_icon_btn("icon-close.png", "✕", "Cerrar Mint Ink Toolbar", G_CALLBACK(+[](GtkWidget*, gpointer d) {
            auto* self = static_cast<FloatingToolbar*>(d);
            if (self->callbacks_.on_quit) self->callbacks_.on_quit();
        }), this, "close-btn");

        std::vector<GtkWidget*> all_items = {
            grip_box,
            btn_passthrough_, btn_laser_, btn_pen_, btn_highlighter_, btn_eraser_,
            btn_color_, btn_undo, btn_redo, btn_clear,
            btn_black_, btn_white_, btn_prev, btn_next, btn_new_page_
        };
        if (btn_start_presentation_) {
            all_items.push_back(btn_start_presentation_);
        }
        all_items.insert(all_items.end(), {
            btn_snap, btn_save_presentation_,
            btn_timer_eye_, timer_box_, btn_rotate, btn_close
        });

        if (layout_metrics_.lanes <= 1) {
            for (GtkWidget* item : all_items) {
                gtk_box_pack_start(GTK_BOX(container_), item, FALSE, FALSE, 0);
            }
        } else {
            const int lanes = layout_metrics_.lanes;
            std::vector<GtkWidget*> lane_boxes;
            lane_boxes.reserve(static_cast<size_t>(lanes));
            std::vector<int> lane_weights(static_cast<size_t>(lanes), 0);
            for (int i = 0; i < lanes; ++i) {
                GtkWidget* lane = gtk_box_new(gtk_ori, layout_metrics_.spacing);
                gtk_box_pack_start(GTK_BOX(container_), lane, FALSE, FALSE, 0);
                lane_boxes.push_back(lane);
            }

            int total_weight = 0;
            for (GtkWidget* item : all_items) {
                total_weight += (item == timer_box_) ? (timer_visible_ ? 3 : 0) : 1;
            }
            const int target_per_lane = std::max(1, (total_weight + lanes - 1) / lanes);

            int current_lane = 0;
            for (GtkWidget* item : all_items) {
                const int w = (item == timer_box_) ? (timer_visible_ ? 3 : 0) : 1;
                if (current_lane + 1 < lanes &&
                    lane_weights[static_cast<size_t>(current_lane)] > 0 &&
                    lane_weights[static_cast<size_t>(current_lane)] + w > target_per_lane) {
                    ++current_lane;
                }
                gtk_box_pack_start(GTK_BOX(lane_boxes[static_cast<size_t>(current_lane)]), item, FALSE, FALSE, 0);
                lane_weights[static_cast<size_t>(current_lane)] += w;
            }
        }
    }

    gtk_container_add(GTK_CONTAINER(window_), container_);
    gtk_widget_show_all(container_);
    if (!collapsed_ && timer_box_) {
        gtk_widget_set_visible(timer_box_, timer_visible_ ? TRUE : FALSE);
    }
    gtk_window_resize(GTK_WINDOW(window_), 1, 1);

    if (allow_overflow_retry && !collapsed_) {
        GtkRequisition nat{};
        gtk_widget_get_preferred_size(window_, nullptr, &nat);
        const int max_w = std::max(120, monitor_geom.width - 8);
        const int max_h = std::max(120, monitor_geom.height - 8);
        if (nat.width > max_w || nat.height > max_h) {
            const int next_lanes = (layout_metrics_.lanes < 4) ? (layout_metrics_.lanes + 1) : layout_metrics_.lanes;
            const double shrink = std::min(0.85, std::min(static_cast<double>(max_w) / std::max(1, nat.width),
                                                          static_cast<double>(max_h) / std::max(1, nat.height)));
            const double cur_s = static_cast<double>(layout_metrics_.icon_px) / 28.0;
            const double next_s = (next_lanes > layout_metrics_.lanes) ? cur_s : std::max(0.50, cur_s * shrink);
            const ToolbarLayoutMetrics fallback = detail::metrics_for_scale(next_s, next_lanes);
            if (fallback != layout_metrics_) {
                rebuild_ui_with_metrics(fallback, monitor_geom, false);
                return;
            }
        }
    }

    clamp_current_position();
    sync_tool_state(current_tool_, current_backdrop_, current_color_);
    sync_presentation_mode(presentation_mode_active_);
}

void FloatingToolbar::handle_screen_changed() {
    if (!window_) {
        return;
    }
    const GdkRectangle mon = current_monitor_geometry();
    const ToolbarLayoutMetrics next_metrics = compute_toolbar_layout(
        mon.width, mon.height, orientation_, timer_visible_, collapsed_, presentation_button_available_);
    if (next_metrics != layout_metrics_ ||
        mon.width != last_monitor_geom_.width ||
        mon.height != last_monitor_geom_.height) {
        rebuild_ui();
    } else {
        clamp_current_position();
    }
}

void FloatingToolbar::open_new_page_menu(GtkWidget* anchor, GdkEventButton* event) {
    GtkWidget* menu = gtk_menu_new();
    gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE);

    GtkWidget* slide_item = gtk_menu_item_new_with_label("Nueva diapositiva (Ctrl+M)");
    GtkWidget* page_item = gtk_menu_item_new_with_label("Nueva página (Ctrl+Enter)");

    g_signal_connect(slide_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_new_slide) self->callbacks_.on_new_slide();
        });
    }), this);
    g_signal_connect(page_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_new_page) self->callbacks_.on_new_page();
        });
    }), this);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), slide_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), page_item);
    gtk_menu_attach_to_widget(GTK_MENU(menu), anchor, nullptr);
    g_signal_connect_swapped(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), menu);
    // Se realiza antes de mostrarse para poder marcar la ventana como no
    // activable en Win32 y no robar el foco a la aplicación de destino.
    gtk_widget_realize(menu);
    avoid_activation(menu);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent*>(event));
}

void FloatingToolbar::open_pointer_menu(GtkWidget* anchor, GdkEventButton* event) {
    GtkWidget* menu = gtk_menu_new();
    gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE);

    GtkWidget* laser_item = gtk_menu_item_new_with_label("Puntero láser (Ctrl+L)");
    GtkWidget* halo_item = gtk_menu_item_new_with_label("Resaltador de cursor");

    g_signal_connect(laser_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_tool_selected) self->callbacks_.on_tool_selected(ToolType::LASER);
        });
    }), this);
    g_signal_connect(halo_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_tool_selected) {
                self->callbacks_.on_tool_selected(ToolType::CURSOR_HIGHLIGHT);
            }
        });
    }), this);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), laser_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), halo_item);
    gtk_menu_attach_to_widget(GTK_MENU(menu), anchor, nullptr);
    g_signal_connect_swapped(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), menu);
    gtk_widget_realize(menu);
    avoid_activation(menu);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent*>(event));
}

void FloatingToolbar::open_presentation_menu(GtkWidget* anchor, GdkEventButton* event) {
    GtkWidget* menu = gtk_menu_new();
    gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE);

    GtkWidget* save_item = gtk_menu_item_new_with_label("Guardar trazos en copia anotada");
    GtkWidget* prev_item = gtk_menu_item_new_with_label("Página / diapositiva anterior (-1)");
    GtkWidget* next_item = gtk_menu_item_new_with_label("Página / diapositiva siguiente (+1)");

    g_signal_connect(save_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_save_presentation) self->callbacks_.on_save_presentation();
        });
    }), this);
    g_signal_connect(prev_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_adjust_page) self->callbacks_.on_adjust_page(-1);
        });
    }), this);
    g_signal_connect(next_item, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer data) {
        auto* self = static_cast<FloatingToolbar*>(data);
        run_after_menu_closes([self] {
            if (self->callbacks_.on_adjust_page) self->callbacks_.on_adjust_page(1);
        });
    }), this);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), save_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), prev_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), next_item);
    gtk_menu_attach_to_widget(GTK_MENU(menu), anchor, nullptr);
    g_signal_connect_swapped(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), menu);
    gtk_widget_realize(menu);
    avoid_activation(menu);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent*>(event));
}

void FloatingToolbar::sync_presentation_status(bool detected,
                                               bool is_pptx,
                                               const std::string& doc_name,
                                               int current_page,
                                               int total_pages) {
    const bool show_presentation_button = detected && is_pptx;
    if (show_presentation_button != presentation_button_available_) {
        presentation_button_available_ = show_presentation_button;
        if (window_ && !collapsed_) {
            rebuild_ui();
        }
    }
    if (!btn_save_presentation_) return;
    std::string tip;
    if (detected && save_blocked_) {
        tip = "Esta versión no guarda anotaciones en PDF (" + doc_name +
              "). Clic derecho: ajustar página";
        gtk_style_context_remove_class(gtk_widget_get_style_context(btn_save_presentation_), "active-tool");
    } else if (detected) {
        tip = "Guardar trazos en " + doc_name + " (pág. " + std::to_string(current_page);
        if (total_pages > 0) {
            tip += "/" + std::to_string(total_pages);
        }
        tip += "). Clic derecho: ajustar página";
        gtk_style_context_add_class(gtk_widget_get_style_context(btn_save_presentation_), "active-tool");
    } else {
        tip = "Sin documento .pdf/.pptx detectado en pantalla";
        gtk_style_context_remove_class(gtk_widget_get_style_context(btn_save_presentation_), "active-tool");
    }
    gtk_widget_set_tooltip_text(btn_save_presentation_, tip.c_str());
}

void FloatingToolbar::set_save_blocked(bool blocked) {
    save_blocked_ = blocked;
}

void FloatingToolbar::set_save_in_progress(bool saving) {
    if (btn_save_presentation_) {
        gtk_button_set_label(GTK_BUTTON(btn_save_presentation_), saving ? "…" : "💾");
        gtk_widget_set_tooltip_text(
            btn_save_presentation_,
            saving ? "Guardando anotaciones en la presentación…"
                   : "Guardar trazos en el documento (.pdf/.pptx) detectado. Clic derecho: ajustar página");
        gtk_widget_queue_draw(btn_save_presentation_);
    }

    // Mientras se guarda, la barra no admite clics que cambien los trazos.
    if (window_) gtk_widget_set_sensitive(window_, !saving);

    if (saving) {
        if (save_progress_window_) return;

        save_progress_window_ = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_widget_set_name(save_progress_window_, "mint-save-progress");
        gtk_window_set_screen(GTK_WINDOW(save_progress_window_),
                              window_ ? gtk_widget_get_screen(window_) : gdk_screen_get_default());
        gtk_window_set_title(GTK_WINDOW(save_progress_window_), "Mint Ink - Guardando");
        gtk_window_set_decorated(GTK_WINDOW(save_progress_window_), FALSE);
        gtk_window_set_resizable(GTK_WINDOW(save_progress_window_), FALSE);
#ifdef _WIN32
        gtk_window_set_position(GTK_WINDOW(save_progress_window_), GTK_WIN_POS_CENTER_ALWAYS);
#endif
        gtk_window_set_keep_above(GTK_WINDOW(save_progress_window_), TRUE);
        gtk_window_set_skip_taskbar_hint(GTK_WINDOW(save_progress_window_), TRUE);
        gtk_window_set_skip_pager_hint(GTK_WINDOW(save_progress_window_), TRUE);
        gtk_window_set_accept_focus(GTK_WINDOW(save_progress_window_), FALSE);
        gtk_window_set_focus_on_map(GTK_WINDOW(save_progress_window_), FALSE);
        gtk_window_set_type_hint(GTK_WINDOW(save_progress_window_),
                                 GDK_WINDOW_TYPE_HINT_NOTIFICATION);

        GtkWidget* content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
        gtk_container_set_border_width(GTK_CONTAINER(content), 22);
        GtkWidget* spinner = gtk_spinner_new();
        gtk_widget_set_name(spinner, "mint-save-progress-spinner");
        gtk_widget_set_size_request(spinner, 30, 30);
        gtk_spinner_start(GTK_SPINNER(spinner));

        GtkWidget* text_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
        GtkWidget* title = gtk_label_new("Guardando anotaciones en la presentación…");
        gtk_widget_set_name(title, "mint-save-progress-title");
        gtk_widget_set_halign(title, GTK_ALIGN_START);
        GtkWidget* subtitle = gtk_label_new("Mantén abierta la presentación. Esto puede tardar unos segundos.");
        gtk_widget_set_name(subtitle, "mint-save-progress-subtitle");
        gtk_widget_set_halign(subtitle, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(text_box), title, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(text_box), subtitle, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(content), spinner, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(content), text_box, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(save_progress_window_), content);

        static const char* progress_css =
            "#mint-save-progress { background-color: #182230; border: 1px solid #5b9bea; border-radius: 14px; }"
            "#mint-save-progress-title { color: #ffffff; font-size: 17px; font-weight: bold; }"
            "#mint-save-progress-subtitle { color: #d5deea; font-size: 12px; }"
            "#mint-save-progress-spinner { color: #69a9ff; }";
        static GdkScreen* styled_screen = nullptr;
        GdkScreen* screen = gtk_widget_get_screen(save_progress_window_);
        if (screen && screen != styled_screen) {
            GtkCssProvider* provider = gtk_css_provider_new();
            GError* css_error = nullptr;
            if (gtk_css_provider_load_from_data(provider, progress_css, -1, &css_error)) {
                gtk_style_context_add_provider_for_screen(
                    screen, GTK_STYLE_PROVIDER(provider),
                    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
                styled_screen = screen;
            }
            if (css_error) g_error_free(css_error);
            g_object_unref(provider);
        }

#ifndef _WIN32
        // Como la barra y los avisos, queda fuera del gestor de ventanas: así
        // se ve por encima del editor, del lienzo y de una proyección.
        gtk_widget_realize(save_progress_window_);
        GdkWindow* unmanaged = gtk_widget_get_window(save_progress_window_);
        if (unmanaged) gdk_window_set_override_redirect(unmanaged, TRUE);
#endif
        gtk_widget_show_all(save_progress_window_);
        avoid_activation(save_progress_window_);
        GdkWindow* progress_gdk_window = gtk_widget_get_window(save_progress_window_);
#ifndef _WIN32
        // Sin gestor de ventanas hay que centrarla a mano en el monitor de la barra.
        GdkWindow* toolbar_window = window_ ? gtk_widget_get_window(window_) : nullptr;
        if (toolbar_window) {
            GdkRectangle area{};
            gdk_monitor_get_geometry(
                gdk_display_get_monitor_at_window(
                    gdk_window_get_display(toolbar_window), toolbar_window),
                &area);
            int width = 0;
            int height = 0;
            gtk_window_get_size(GTK_WINDOW(save_progress_window_), &width, &height);
            gtk_window_move(GTK_WINDOW(save_progress_window_),
                            area.x + std::max(0, (area.width - width) / 2),
                            area.y + std::max(0, (area.height - height) / 2));
        }
#endif
        if (progress_gdk_window) gdk_window_raise(progress_gdk_window);
    } else if (save_progress_window_) {
        gtk_widget_destroy(save_progress_window_);
        save_progress_window_ = nullptr;
    }
}

void FloatingToolbar::sync_presentation_mode(bool active) {
    presentation_mode_active_ = active;
    if (!btn_start_presentation_) return;
    GtkStyleContext* ctx = gtk_widget_get_style_context(btn_start_presentation_);
    if (active) {
        gtk_style_context_add_class(ctx, "active-tool");
        gtk_widget_set_tooltip_text(btn_start_presentation_,
            "Salir del modo presentación (Esc)");
    } else {
        gtk_style_context_remove_class(ctx, "active-tool");
        gtk_widget_set_tooltip_text(btn_start_presentation_,
            "Iniciar presentación (F5; Ctrl+F5 en OnlyOffice). Clic derecho: desde la diapositiva actual (Shift+F5)");
    }
}

void FloatingToolbar::build_color_popover() {
    if (!btn_color_) {
        return;
    }

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);

    color_chooser_ = gtk_color_chooser_widget_new();
    GdkRGBA rgba{};
    if (gdk_rgba_parse(&rgba, current_color_.c_str())) {
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(color_chooser_), &rgba);
    }
    gtk_box_pack_start(GTK_BOX(box), color_chooser_, TRUE, TRUE, 0);

    GtkWidget* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* cancel_btn = gtk_button_new_with_label("Cancelar");
    g_signal_connect(cancel_btn, "clicked", G_CALLBACK(+[](GtkWidget*, gpointer d) {
        static_cast<FloatingToolbar*>(d)->color_popup_.hide();
    }), this);
    gtk_box_pack_start(GTK_BOX(buttons), cancel_btn, TRUE, TRUE, 0);

    GtkWidget* apply_btn = gtk_button_new_with_label("Aplicar");
    gtk_style_context_add_class(gtk_widget_get_style_context(apply_btn), "suggested-action");
    g_signal_connect(apply_btn, "clicked", G_CALLBACK(+[](GtkWidget*, gpointer d) {
        auto* self = static_cast<FloatingToolbar*>(d);
        self->commit_color_from_chooser();
        self->color_popup_.hide();
    }), this);
    gtk_box_pack_start(GTK_BOX(buttons), apply_btn, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), buttons, FALSE, FALSE, 0);

    color_popup_.set_on_hide([this] {
        if (window_) {
            gtk_window_set_accept_focus(GTK_WINDOW(window_), FALSE);
        }
    });
    color_popup_.init(box);
}

void FloatingToolbar::commit_color_from_chooser() {
    if (!color_chooser_) {
        return;
    }
    GdkRGBA rgba{};
    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(color_chooser_), &rgba);
    char hex[8]{};
    std::snprintf(hex, sizeof(hex), "#%02X%02X%02X",
                  static_cast<int>(rgba.red * 255.0 + 0.5),
                  static_cast<int>(rgba.green * 255.0 + 0.5),
                  static_cast<int>(rgba.blue * 255.0 + 0.5));
    if (callbacks_.on_color_selected) {
        callbacks_.on_color_selected(hex);
    }
}

void FloatingToolbar::show() {
    if (window_) {
        gtk_widget_show(window_);
        raise_window();
    }
}

void FloatingToolbar::raise_window() {
    if (!window_) return;
    GdkWindow* gdk_win = gtk_widget_get_window(window_);
    if (gdk_win) {
        gdk_window_raise(gdk_win);
    }
}

void FloatingToolbar::hide_for_snapshot(bool hide) {
    if (!window_) return;
    if (hide) {
        timer_popover_.hide();
        color_popup_.hide();
        gtk_widget_hide(window_);
    } else {
        gtk_widget_show(window_);
        raise_window();
    }
}

void FloatingToolbar::sync_tool_state(ToolType tool, BackdropMode backdrop, const std::string& color_hex) {
    current_tool_ = tool;
    current_backdrop_ = backdrop;
    current_color_ = color_hex;
    if (collapsed_) return;

    set_class(btn_passthrough_, "active-tool", tool == ToolType::PASSTHROUGH);
    set_class(btn_laser_, "active-tool",
              tool == ToolType::LASER || tool == ToolType::CURSOR_HIGHLIGHT);
    set_class(btn_pen_, "active-tool", tool == ToolType::PEN);
    set_class(btn_highlighter_, "active-tool", tool == ToolType::HIGHLIGHTER);
    set_class(btn_eraser_, "active-tool", tool == ToolType::ERASER_STROKE);
    set_class(btn_black_, "active-tool", backdrop == BackdropMode::BLACK);
    set_class(btn_white_, "active-tool", backdrop == BackdropMode::WHITE);
    update_color_button_css();
}

void FloatingToolbar::update_color_button_css() {
    if (!btn_color_) return;
    GtkCssProvider* prov = gtk_css_provider_new();
    const std::string css = "button { border-bottom: 4px solid " + current_color_ + "; }";
    gtk_css_provider_load_from_data(prov, css.c_str(), -1, nullptr);
    gtk_style_context_add_provider(
        gtk_widget_get_style_context(btn_color_),
        GTK_STYLE_PROVIDER(prov),
        GTK_STYLE_PROVIDER_PRIORITY_USER);
    g_object_unref(prov);
}

void FloatingToolbar::sync_timer_display(const std::string& text,
                                         TimerStatus status,
                                         bool is_running,
                                         bool is_visible) {
    timer_visible_ = is_visible;
    if (collapsed_ || !btn_timer_display_) return;

    gtk_button_set_label(GTK_BUTTON(btn_timer_display_), text.c_str());
    if (btn_timer_play_) {
        // icon-play-timer.png sólo representa "iniciar"; al estar en marcha se
        // muestra el glifo de pausa.
        if (is_running) {
            gtk_button_set_image(GTK_BUTTON(btn_timer_play_), nullptr);
            gtk_button_set_label(GTK_BUTTON(btn_timer_play_), "⏸");
        } else {
            gtk_button_set_label(GTK_BUTTON(btn_timer_play_), "");
            if (GdkPixbuf* pixbuf = load_icon("icon-play-timer.png", layout_metrics_.icon_px)) {
                gtk_button_set_image(GTK_BUTTON(btn_timer_play_),
                                     gtk_image_new_from_pixbuf(pixbuf));
            } else {
                gtk_button_set_label(GTK_BUTTON(btn_timer_play_), "▶");
            }
        }
    }
    if (timer_box_) {
        gtk_widget_set_visible(timer_box_, is_visible ? TRUE : FALSE);
    }

    set_class(btn_timer_display_, "timer-warning", status == TimerStatus::WARNING);
    set_class(btn_timer_display_, "timer-overtime", status == TimerStatus::EXPIRED_OVERTIME);
}

void FloatingToolbar::set_timer_config_values(TimerMode mode, uint32_t duration_sec) {
    current_timer_mode_ = mode;
    current_countdown_sec_ = duration_sec;
}

/*Window FloatingToolbar::x11_window_id() const {
    if (!window_) return None;
    GdkWindow* gdk_win = gtk_widget_get_window(window_);
    if (!gdk_win) return None;
    return GDK_WINDOW_XID(gdk_win);
}*/

NativeWindowHandle FloatingToolbar::native_window_id() const {
  if (!window_ || !gtk_widget_get_realized(window_)){
    return 0;
  }
  GdkWindow* gdk_win = gtk_widget_get_window(window_);
  if (!gdk_win) {
    return 0;
  }
#ifdef _WIN32
  return static_cast<HWND>(gdk_win32_window_get_handle(gdk_win));
#else
  return GDK_WINDOW_XID(gdk_win);
#endif
}

void FloatingToolbar::center_position(int& cx, int& cy) const {
    if (!window_) {
        cx = 0;
        cy = 0;
        return;
    }
    int x = 0, y = 0, w = 0, h = 0;
    gtk_window_get_position(GTK_WINDOW(window_), &x, &y);
    gtk_window_get_size(GTK_WINDOW(window_), &w, &h);
    cx = x + w / 2;
    cy = y + h / 2;
}

}  // namespace mint_ink
