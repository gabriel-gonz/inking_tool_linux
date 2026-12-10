#pragma once

#include "core/types.hpp"
#ifdef _WIN32
#include "platform/win32/win32_monitor.hpp"
#else
#include "platform/x11/xrandr_monitor.hpp"
#endif

#include <gtk/gtk.h>

#include <string>

namespace mint_ink {

/**
 * @brief Large floating HUD that shows the timer digits while the timer is in use.
 */
class TimerDisplay {
public:
    void init();
    void sync(const std::string& text, TimerStatus status, bool visible,
              const MonitorRect& monitor, const MonitorRect& anchor);
    void set_suspended(bool suspended);
    void hide();

private:
    GtkWidget* window_{nullptr};
    GtkWidget* label_{nullptr};
    bool suspended_{false};
    bool shown_{false};
    int last_x_{-1};
    int last_y_{-1};
    TimerStatus last_status_{TimerStatus::IDLE};
    std::string last_text_;

    // Posición manual: al arrastrar el HUD se desacopla del ancla (la barra de
    // herramientas) y conserva su sitio hasta un doble clic, que lo devuelve a
    // la colocación automática.
    bool has_custom_position_{false};
    int custom_x_{0};
    int custom_y_{0};
    bool dragging_{false};
    int drag_start_root_x_{0};
    int drag_start_root_y_{0};
    int drag_start_win_x_{0};
    int drag_start_win_y_{0};
    MonitorRect last_monitor_{};
    MonitorRect last_anchor_{};

    void place(const MonitorRect& monitor, const MonitorRect& anchor);
    void clamp_to_monitor(int& x, int& y, int width, int height) const;
    void apply_status(TimerStatus status);

    static gboolean on_button_press(GtkWidget* widget, GdkEventButton* event, gpointer data);
    static gboolean on_drag_motion(GtkWidget* widget, GdkEventMotion* event, gpointer data);
    static gboolean on_drag_release(GtkWidget* widget, GdkEventButton* event, gpointer data);
};

}  // namespace mint_ink
