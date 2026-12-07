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

    void place(const MonitorRect& monitor, const MonitorRect& anchor);
    void apply_status(TimerStatus status);
};

}  // namespace mint_ink
