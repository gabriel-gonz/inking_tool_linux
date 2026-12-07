#pragma once

#include <gtk/gtk.h>

#include <functional>

namespace mint_ink {

/**
 * @brief Borderless override-redirect popup window anchored to a toolbar widget.
 *
 * GtkPopover mispositions content when the toplevel window is smaller than the
 * popover (our toolbar is only a few pixels tall), so floating panels are shown
 * in an independent GTK_WINDOW_POPUP placed relative to the anchor widget.
 */
class PopupWindow {
public:
    using HideCallback = std::function<void()>;

    void init(GtkWidget* content);
    void open(GtkWidget* anchor, bool to_the_right);
    void hide();
    void destroy();

    // Permite arrastrar el popup con el ratón. La posición movida se conserva
    // al cerrar y reabrir, desacoplándolo del ancla (la barra de herramientas).
    void set_movable(bool movable) { movable_ = movable; }

    [[nodiscard]] bool is_open() const { return open_; }
    [[nodiscard]] GtkWidget* window() const { return window_; }

    void set_on_hide(HideCallback callback) { on_hide_ = std::move(callback); }

private:
    GtkWidget* window_{nullptr};
    GtkWidget* content_{nullptr};
    HideCallback on_hide_;
    GdkSeat* seat_{nullptr};
    bool keyboard_grabbed_{false};
    bool open_{false};
    void* saved_foreground_{nullptr};
    bool movable_{false};
    bool dragging_{false};
    int drag_start_root_x_{0};
    int drag_start_root_y_{0};
    int drag_start_win_x_{0};
    int drag_start_win_y_{0};
    bool has_custom_position_{false};
    int custom_x_{0};
    int custom_y_{0};

    void close();
    void release_grab();
    // En Windows el popup puede robar el foco; guardamos la ventana externa
    // que lo tenía para devolvérselo al cerrar (SendInput depende de ella).
    void remember_foreground();
    void restore_foreground();
    void position(GtkWidget* anchor, bool to_the_right, int width, int height);
    void clamp_to_monitor(int& x, int& y, int width, int height) const;

    static gboolean on_button_press(GtkWidget* widget, GdkEventButton* event, gpointer data);
    static gboolean on_drag_motion(GtkWidget* widget, GdkEventMotion* event, gpointer data);
    static gboolean on_drag_release(GtkWidget* widget, GdkEventButton* event, gpointer data);
    static gboolean on_key_press(GtkWidget* widget, GdkEventKey* event, gpointer data);
    static gboolean on_grab_broken(GtkWidget* widget, GdkEventGrabBroken* event, gpointer data);
};

}  // namespace mint_ink
