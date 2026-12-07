#include "ui/popup_window.hpp"

#include <algorithm>

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#endif

namespace mint_ink {

void PopupWindow::init(GtkWidget* content) {
    content_ = content;
    window_ = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window_), FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(window_), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(window_), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(window_), GDK_WINDOW_TYPE_HINT_POPUP_MENU);
    gtk_window_set_accept_focus(GTK_WINDOW(window_), TRUE);
    gtk_window_set_focus_on_map(GTK_WINDOW(window_), TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(window_), "mint-popup");
    gtk_widget_add_events(window_,
                          GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                              GDK_POINTER_MOTION_MASK | GDK_BUTTON1_MOTION_MASK);

    gtk_container_add(GTK_CONTAINER(window_), content);
    gtk_widget_show_all(content_);

    g_signal_connect(window_, "button-press-event", G_CALLBACK(on_button_press), this);
    g_signal_connect(window_, "motion-notify-event", G_CALLBACK(on_drag_motion), this);
    g_signal_connect(window_, "button-release-event", G_CALLBACK(on_drag_release), this);
    g_signal_connect(window_, "key-press-event", G_CALLBACK(on_key_press), this);
    g_signal_connect(window_, "grab-broken-event", G_CALLBACK(on_grab_broken), this);
}

void PopupWindow::open(GtkWidget* anchor, bool to_the_right) {
    if (!window_ || !content_ || !anchor) {
        return;
    }

    remember_foreground();

    gtk_widget_show_all(content_);
    gtk_widget_show(window_);

    GtkRequisition req{};
    gtk_widget_get_preferred_size(content_, nullptr, &req);
    position(anchor, to_the_right, req.width, req.height);
    gtk_window_resize(GTK_WINDOW(window_), req.width, req.height);

    if (GdkWindow* gdk_window = gtk_widget_get_window(window_)) {
        gdk_window_raise(gdk_window);
    }
    gtk_grab_add(window_);
    if (GdkWindow* gdk_window = gtk_widget_get_window(window_)) {
        seat_ = gdk_display_get_default_seat(gdk_display_get_default());
        if (seat_) {
            keyboard_grabbed_ = gdk_seat_grab(seat_, gdk_window, GDK_SEAT_CAPABILITY_KEYBOARD,
                                              FALSE, nullptr, nullptr, nullptr, nullptr) == GDK_GRAB_SUCCESS;
        }
    }
    open_ = true;
}

void PopupWindow::position(GtkWidget* anchor, bool to_the_right, int width, int height) {
    int x = 0;
    int y = 0;

    if (has_custom_position_) {
        // El usuario arrastró el popup: respetamos su posición y dejamos de
        // anclarlo a la barra de herramientas.
        x = custom_x_;
        y = custom_y_;
    } else {
        GtkWidget* toplevel = gtk_widget_get_toplevel(anchor);
        GdkWindow* top_window = gtk_widget_get_window(toplevel);
        if (!top_window) {
            return;
        }

        GtkAllocation allocation{};
        gtk_widget_get_allocation(anchor, &allocation);

        int local_x = 0;
        int local_y = 0;
        if (!gtk_widget_translate_coordinates(anchor, toplevel, 0, 0, &local_x, &local_y)) {
            local_x = allocation.x;
            local_y = allocation.y;
        }

        int root_x = 0;
        int root_y = 0;
        gdk_window_get_root_coords(top_window, 0, 0, &root_x, &root_y);

        const int anchor_x = root_x + local_x;
        const int anchor_y = root_y + local_y;
        const int gap = 4;

        if (to_the_right) {
            x = anchor_x + allocation.width + gap;
            y = anchor_y + allocation.height / 2 - height / 2;
        } else {
            x = anchor_x + allocation.width / 2 - width / 2;
            y = anchor_y + allocation.height + gap;
        }
    }

    clamp_to_monitor(x, y, width, height);
    gtk_window_move(GTK_WINDOW(window_), x, y);
}

void PopupWindow::clamp_to_monitor(int& x, int& y, int width, int height) const {
    GdkDisplay* display = gdk_display_get_default();
    if (!display) {
        return;
    }
    GdkMonitor* monitor =
        gdk_display_get_monitor_at_point(display, x + width / 2, y + height / 2);
    if (!monitor) {
        return;
    }
    GdkRectangle geometry{};
    gdk_monitor_get_geometry(monitor, &geometry);
    x = std::clamp(x, geometry.x, std::max(geometry.x, geometry.x + geometry.width - width));
    y = std::clamp(y, geometry.y, std::max(geometry.y, geometry.y + geometry.height - height));
}

void PopupWindow::release_grab() {
    if (keyboard_grabbed_ && seat_) {
        gdk_seat_ungrab(seat_);
    }
    keyboard_grabbed_ = false;
    seat_ = nullptr;
    gtk_grab_remove(window_);
}

void PopupWindow::close() {
    if (!window_ || !open_) {
        return;
    }
    release_grab();
    open_ = false;
    gtk_widget_hide(window_);
    if (on_hide_) {
        on_hide_();
    }
    restore_foreground();
}

void PopupWindow::hide() {
    close();
}

void PopupWindow::destroy() {
    if (!window_) {
        return;
    }
    if (open_) {
        release_grab();
        open_ = false;
    }
    gtk_widget_destroy(window_);
    window_ = nullptr;
    content_ = nullptr;
    restore_foreground();
}

void PopupWindow::remember_foreground() {
#ifdef _WIN32
    if (saved_foreground_) {
        return;
    }
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) {
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) {
        return;
    }
    saved_foreground_ = fg;
#endif
}

void PopupWindow::restore_foreground() {
#ifdef _WIN32
    HWND target = static_cast<HWND>(saved_foreground_);
    saved_foreground_ = nullptr;
    if (!target || !IsWindow(target)) {
        return;
    }
    HWND fg = GetForegroundWindow();
    if (fg == target) {
        return;
    }
    // Si mientras el popup estaba abierto el usuario dio foco a otra app,
    // respetamos esa elección y no se lo devolvemos a la presentación.
    if (fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid != GetCurrentProcessId()) {
            return;
        }
    }
    SetForegroundWindow(target);
#endif
}

gboolean PopupWindow::on_button_press(GtkWidget* widget, GdkEventButton* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<PopupWindow*>(data);
    if (!self->window_ || !event) {
        return FALSE;
    }

    GdkWindow* gdk_window = gtk_widget_get_window(self->window_);
    if (!gdk_window) {
        return FALSE;
    }

    int root_x = 0;
    int root_y = 0;
    gdk_window_get_root_coords(gdk_window, 0, 0, &root_x, &root_y);

    GtkAllocation allocation{};
    gtk_widget_get_allocation(self->window_, &allocation);

    const bool inside = event->x_root >= root_x && event->x_root < root_x + allocation.width &&
                        event->y_root >= root_y && event->y_root < root_y + allocation.height;
    if (!inside) {
        self->close();
        return TRUE;
    }

    if (self->movable_ && event->button == 1) {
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

gboolean PopupWindow::on_drag_motion(GtkWidget* widget, GdkEventMotion* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<PopupWindow*>(data);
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
    return TRUE;
}

gboolean PopupWindow::on_drag_release(GtkWidget* widget, GdkEventButton* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<PopupWindow*>(data);
    if (!self->dragging_ || !self->window_ || !event) {
        return FALSE;
    }
    self->dragging_ = false;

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
    return TRUE;
}

gboolean PopupWindow::on_key_press(GtkWidget* widget, GdkEventKey* event, gpointer data) {
    (void)widget;
    auto* self = static_cast<PopupWindow*>(data);
    if (event && event->keyval == GDK_KEY_Escape) {
        self->close();
        return TRUE;
    }
    return FALSE;
}

gboolean PopupWindow::on_grab_broken(GtkWidget* widget, GdkEventGrabBroken* event, gpointer data) {
    (void)widget;
    (void)event;
    auto* self = static_cast<PopupWindow*>(data);
    self->close();
    return FALSE;
}

}  // namespace mint_ink
