#include "ui/timer_display.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#include <gdk/gdkwin32.h>
#endif

#include <algorithm>

namespace mint_ink {

namespace {

void set_class(GtkWidget* widget, const char* cls, bool enabled) {
    if (!widget) return;
    GtkStyleContext* context = gtk_widget_get_style_context(widget);
    if (enabled) {
        gtk_style_context_add_class(context, cls);
    } else {
        gtk_style_context_remove_class(context, cls);
    }
}

}  // namespace

void TimerDisplay::init() {
    window_ = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window_), FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(window_), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(window_), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(window_), GDK_WINDOW_TYPE_HINT_POPUP_MENU);
    gtk_window_set_accept_focus(GTK_WINDOW(window_), FALSE);
    gtk_window_set_focus_on_map(GTK_WINDOW(window_), FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(window_), "mint-timer-hud");

    label_ = gtk_label_new("00:00:00");
    gtk_widget_set_size_request(label_, 420, 120);
    gtk_label_set_xalign(GTK_LABEL(label_), 0.5);
    gtk_label_set_yalign(GTK_LABEL(label_), 0.5);
    gtk_widget_set_can_focus(label_, FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(label_), "big-timer");
    gtk_container_add(GTK_CONTAINER(window_), label_);

    // El HUD debe recibir el puntero para poder arrastrarse.
    gtk_widget_add_events(window_, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                      GDK_POINTER_MOTION_MASK | GDK_BUTTON1_MOTION_MASK);
    g_signal_connect(window_, "button-press-event", G_CALLBACK(on_button_press), this);
    g_signal_connect(window_, "motion-notify-event", G_CALLBACK(on_drag_motion), this);
    g_signal_connect(window_, "button-release-event", G_CALLBACK(on_drag_release), this);

    gtk_widget_realize(window_);
    if (GdkWindow* gdk_window = gtk_widget_get_window(window_)) {
        GdkDisplay* display = gdk_display_get_default();
        if (display) {
            if (GdkCursor* cursor = gdk_cursor_new_from_name(display, "move")) {
                gdk_window_set_cursor(gdk_window, cursor);
                g_object_unref(cursor);
            }
        }
#ifdef _WIN32
        HWND hwnd = static_cast<HWND>(gdk_win32_window_get_handle(gdk_window));
        if (hwnd && IsWindow(hwnd)) {
            LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            ex_style &= ~WS_EX_TRANSPARENT;
            ex_style |= (WS_EX_LAYERED | WS_EX_NOACTIVATE);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex_style);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
#endif
    }
}

void TimerDisplay::sync(const std::string& text, TimerStatus status, bool visible,
                        const MonitorRect& monitor, const MonitorRect& anchor) {
    if (!window_ || !label_) {
        return;
    }

    if (text != last_text_) {
        gtk_label_set_text(GTK_LABEL(label_), text.c_str());
        last_text_ = text;
    }
    if (status != last_status_) {
        apply_status(status);
        last_status_ = status;
    }

    const bool should_show = visible && !suspended_ && status != TimerStatus::IDLE;
    if (!should_show) {
        if (shown_) {
            gtk_widget_hide(window_);
            shown_ = false;
            last_x_ = -1;
            last_y_ = -1;
        }
        return;
    }

    if (!shown_) {
        gtk_widget_show_all(window_);
        shown_ = true;
        last_x_ = -1;
        last_y_ = -1;
    }
    place(monitor, anchor);

    if (GdkWindow* gdk_window = gtk_widget_get_window(window_)) {
        gdk_window_raise(gdk_window);
    }
}

void TimerDisplay::place(const MonitorRect& monitor, const MonitorRect& anchor) {
    if (monitor.width <= 0 || monitor.height <= 0) {
        return;
    }
    last_monitor_ = monitor;
    last_anchor_ = anchor;

    // Mientras se arrastra mandan los eventos de movimiento, no el ancla.
    if (dragging_) {
        return;
    }

    int width = 0;
    int height = 0;
    gtk_window_get_size(GTK_WINDOW(window_), &width, &height);
    if (width <= 1 || height <= 1) {
        width = 440;
        height = 140;
    }

    const int margin = 10;
    int x = 0;
    int y = 0;
    if (has_custom_position_) {
        // El usuario movió el HUD: respetamos su posición y dejamos de anclarlo
        // a la barra de herramientas.
        x = custom_x_;
        y = custom_y_;
    } else if (anchor.width > 0 && anchor.height > 0) {
        x = anchor.x + anchor.width / 2 - width / 2;
        y = anchor.y + anchor.height + margin;
        if (y + height > monitor.y + monitor.height - margin) {
            y = anchor.y - height - margin;
        }
    } else {
        x = monitor.x + monitor.width / 2 - width / 2;
        y = monitor.y + margin;
    }

    clamp_to_monitor(x, y, width, height);

    if (has_custom_position_) {
        custom_x_ = x;
        custom_y_ = y;
    }

    if (x != last_x_ || y != last_y_) {
        gtk_window_move(GTK_WINDOW(window_), x, y);
        last_x_ = x;
        last_y_ = y;
    }
}

void TimerDisplay::clamp_to_monitor(int& x, int& y, int width, int height) const {
    if (last_monitor_.width <= 0 || last_monitor_.height <= 0) {
        return;
    }
    const int margin = 10;
    const int min_x = last_monitor_.x + margin;
    const int max_x = last_monitor_.x + last_monitor_.width - width - margin;
    const int min_y = last_monitor_.y + margin;
    const int max_y = last_monitor_.y + last_monitor_.height - height - margin;
    x = std::clamp(x, min_x, std::max(min_x, max_x));
    y = std::clamp(y, min_y, std::max(min_y, max_y));
}

gboolean TimerDisplay::on_button_press(GtkWidget* widget, GdkEventButton* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<TimerDisplay*>(data);
    if (!self->window_ || !event) {
        return FALSE;
    }

    if (event->type == GDK_2BUTTON_PRESS && event->button == 1) {
        // Doble clic: vuelve a la colocación automática junto a la barra.
        self->has_custom_position_ = false;
        self->last_x_ = -1;
        self->last_y_ = -1;
        self->place(self->last_monitor_, self->last_anchor_);
        return TRUE;
    }

    if (event->button == 1) {
        self->dragging_ = true;
        self->drag_start_root_x_ = static_cast<int>(event->x_root);
        self->drag_start_root_y_ = static_cast<int>(event->y_root);
        int win_x = 0;
        int win_y = 0;
        gtk_window_get_position(GTK_WINDOW(self->window_), &win_x, &win_y);
        self->drag_start_win_x_ = win_x;
        self->drag_start_win_y_ = win_y;
        return TRUE;
    }
    return FALSE;
}

gboolean TimerDisplay::on_drag_motion(GtkWidget* widget, GdkEventMotion* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<TimerDisplay*>(data);
    if (!self->dragging_ || !self->window_ || !event) {
        return FALSE;
    }

    int width = 0;
    int height = 0;
    gtk_window_get_size(GTK_WINDOW(self->window_), &width, &height);

    int x = self->drag_start_win_x_ + static_cast<int>(event->x_root) - self->drag_start_root_x_;
    int y = self->drag_start_win_y_ + static_cast<int>(event->y_root) - self->drag_start_root_y_;
    self->clamp_to_monitor(x, y, width, height);
    gtk_window_move(GTK_WINDOW(self->window_), x, y);

    self->custom_x_ = x;
    self->custom_y_ = y;
    self->has_custom_position_ = true;
    self->last_x_ = x;
    self->last_y_ = y;
    return TRUE;
}

gboolean TimerDisplay::on_drag_release(GtkWidget* widget, GdkEventButton* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<TimerDisplay*>(data);
    if (!self->dragging_ || !event) {
        return FALSE;
    }
    self->dragging_ = false;
    return TRUE;
}

void TimerDisplay::apply_status(TimerStatus status) {
    set_class(label_, "timer-warning", status == TimerStatus::WARNING);
    set_class(label_, "timer-overtime", status == TimerStatus::EXPIRED_OVERTIME);
}

void TimerDisplay::set_suspended(bool suspended) {
    suspended_ = suspended;
    if (suspended_ && window_ && shown_) {
        gtk_widget_hide(window_);
        shown_ = false;
        last_x_ = -1;
        last_y_ = -1;
    }
}

void TimerDisplay::hide() {
    if (window_ && shown_) {
        gtk_widget_hide(window_);
        shown_ = false;
        last_x_ = -1;
        last_y_ = -1;
    }
}

}  // namespace mint_ink