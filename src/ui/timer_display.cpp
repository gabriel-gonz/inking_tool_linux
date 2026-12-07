#include "ui/timer_display.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#include <gdk/gdkwin32.h>
#else
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>
#include <gdk/gdkx.h>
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

    gtk_widget_realize(window_);
    if (GdkWindow* gdk_window = gtk_widget_get_window(window_)) {
#ifdef _WIN32
        HWND hwnd = static_cast<HWND>(gdk_win32_window_get_handle(gdk_window));
        if (hwnd && IsWindow(hwnd)) {
            LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            ex_style |= (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex_style);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
#else
        Display* display = gdk_x11_display_get_xdisplay(gdk_display_get_default());
        if (display) {
            XserverRegion empty = XFixesCreateRegion(display, nullptr, 0);
            XFixesSetWindowShapeRegion(display, GDK_WINDOW_XID(gdk_window), ShapeInput, 0, 0, empty);
            XFixesDestroyRegion(display, empty);
            XFlush(display);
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
    if (anchor.width > 0 && anchor.height > 0) {
        x = anchor.x + anchor.width / 2 - width / 2;
        y = anchor.y + anchor.height + margin;
        if (y + height > monitor.y + monitor.height - margin) {
            y = anchor.y - height - margin;
        }
    } else {
        x = monitor.x + monitor.width / 2 - width / 2;
        y = monitor.y + margin;
    }

    const int min_x = monitor.x + margin;
    const int max_x = monitor.x + monitor.width - width - margin;
    const int min_y = monitor.y + margin;
    const int max_y = monitor.y + monitor.height - height - margin;
    x = std::clamp(x, min_x, std::max(min_x, max_x));
    y = std::clamp(y, min_y, std::max(min_y, max_y));

    if (x != last_x_ || y != last_y_) {
        gtk_window_move(GTK_WINDOW(window_), x, y);
        last_x_ = x;
        last_y_ = y;
    }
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