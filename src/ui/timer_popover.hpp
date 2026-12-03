#pragma once

#include "core/types.hpp"

#include <gtk/gtk.h>

#include <functional>

namespace mint_ink {

/**
 * @brief Popover attached to the toolbar timer display to configure Stopwatch vs Countdown duration.
 */
class TimerPopover {
public:
    using ApplyCallback = std::function<void(TimerMode mode, uint32_t duration_sec)>;

    void init(GtkWidget* relative_to, ApplyCallback on_apply);
    void show(TimerMode current_mode, uint32_t current_duration_sec);

private:
    GtkWidget* popover_{nullptr};
    GtkWidget* mode_stopwatch_btn_{nullptr};
    GtkWidget* mode_countdown_btn_{nullptr};
    GtkWidget* spin_minutes_{nullptr};
    GtkWidget* spin_seconds_{nullptr};
    ApplyCallback on_apply_;

    void apply_and_close();
    void set_preset(uint32_t total_sec);
};

}  // namespace mint_ink
