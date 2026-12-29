#pragma once

#include "core/types.hpp"
#include "ui/popup_window.hpp"
#include "ui/timer_popover.hpp"
#include "ui/toolbar_layout.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#else
#include <X11/Xlib.h>
#endif

#include <gtk/gtk.h>

#include <functional>
#include <string>

namespace mint_ink {

#ifdef _WIN32
using NativeWindowHandle = HWND;
#else
using NativeWindowHandle = Window;
#endif

struct ToolbarCallbacks {
    std::function<void(ToolType)> on_tool_selected;
    std::function<void(BackdropMode)> on_backdrop_toggled;
    std::function<void(const std::string&)> on_color_selected;
    std::function<void()> on_undo;
    std::function<void()> on_redo;
    std::function<void()> on_clear;
    std::function<void()> on_prev_slide;
    std::function<void()> on_next_slide;
    std::function<void()> on_new_default;
    std::function<void()> on_new_slide;
    std::function<void()> on_new_page;
    std::function<void()> on_snapshot;
    std::function<void()> on_save_presentation;
    std::function<void(bool from_current_slide)> on_start_presentation;
    std::function<void(int delta)> on_adjust_page;
    std::function<void()> on_timer_toggle_start_pause;
    std::function<void()> on_timer_reset;
    std::function<void(TimerMode, uint32_t)> on_timer_configured;
    std::function<void(bool visible)> on_timer_visibility_changed;
    std::function<void(bool open)> on_timer_config_visibility;
    std::function<void(Orientation)> on_orientation_changed;
    std::function<void(bool collapsed)> on_collapsed_changed;
    std::function<void(int x, int y, int center_x, int center_y)> on_moved;
    std::function<void()> on_quit;       // botón de cerrar; puede cancelarse
    std::function<void()> on_destroyed;  // la ventana ya no existe
};

/**
 * @brief Draggable, rotatable, collapsible GTK3 floating toolbar with ink controls and timer display.
 */
class FloatingToolbar {
public:
    void init(const AppConfig& cfg, ToolbarCallbacks callbacks);
    void show();
    void raise_window();
    void hide_for_snapshot(bool hide);
    void handle_screen_changed();

    void sync_tool_state(ToolType tool, BackdropMode backdrop, const std::string& color_hex);
    void sync_presentation_status(bool detected, bool is_pptx, const std::string& doc_name, int current_page, int total_pages);
    void sync_presentation_mode(bool active);
    // El documento detectado no admite guardado; se aplica en el siguiente estado.
    void set_save_blocked(bool blocked);
    void set_save_in_progress(bool saving);
    void sync_timer_display(const std::string& text, TimerStatus status, bool is_running, bool is_visible);
    void set_timer_config_values(TimerMode mode, uint32_t duration_sec);

    [[nodiscard]] NativeWindowHandle native_window_id() const;
    void center_position(int& cx, int& cy) const;

private:
    GtkWidget* window_{nullptr};
    GtkWidget* container_{nullptr};
    GtkWidget* btn_passthrough_{nullptr};
    GtkWidget* btn_laser_{nullptr};
    GtkWidget* btn_pen_{nullptr};
    GtkWidget* btn_highlighter_{nullptr};
    GtkWidget* btn_eraser_{nullptr};
    GtkWidget* btn_color_{nullptr};
    GtkWidget* btn_black_{nullptr};
    GtkWidget* btn_white_{nullptr};
    GtkWidget* btn_new_page_{nullptr};
    GtkWidget* btn_save_presentation_{nullptr};
    bool save_blocked_{false};
    GtkWidget* save_progress_window_{nullptr};
    GtkWidget* btn_start_presentation_{nullptr};
    GtkWidget* timer_box_{nullptr};
    GtkWidget* btn_timer_display_{nullptr};
    GtkWidget* btn_timer_play_{nullptr};
    GtkWidget* btn_timer_eye_{nullptr};
    GtkWidget* color_chooser_{nullptr};

    TimerPopover timer_popover_;
    PopupWindow color_popup_;
    ToolbarCallbacks callbacks_;

    Orientation orientation_{Orientation::HORIZONTAL};
    bool collapsed_{false};
    bool timer_visible_{true};
    bool presentation_button_available_{false};
    bool presentation_mode_active_{false};
    TimerMode current_timer_mode_{TimerMode::STOPWATCH};
    uint32_t current_countdown_sec_{900};
    std::string current_color_{"#FF0000"};
    ToolType current_tool_{ToolType::PASSTHROUGH};
    BackdropMode current_backdrop_{BackdropMode::TRANSPARENT};

    bool dragging_{false};
    double drag_start_root_x_{0.0};
    double drag_start_root_y_{0.0};
    int win_start_x_{0};
    int win_start_y_{0};

    GtkCssProvider* css_provider_{nullptr};
    ToolbarLayoutMetrics layout_metrics_{};
    GdkRectangle last_monitor_geom_{0, 0, 0, 0};
    gulong screen_size_changed_id_{0};
    gulong screen_monitors_changed_id_{0};

    void apply_css();
    void apply_responsive_css(const ToolbarLayoutMetrics& m);
    GdkRectangle monitor_geometry_for_point(int x, int y) const;
    GdkRectangle current_monitor_geometry() const;
    void rebuild_ui();
    void rebuild_ui_with_metrics(const ToolbarLayoutMetrics& metrics,
                                 const GdkRectangle& monitor_geom,
                                 bool allow_overflow_retry);
    void clamp_to_monitor(int target_x, int target_y);
    void clamp_current_position();
    void build_color_popover();
    void open_new_page_menu(GtkWidget* anchor, GdkEventButton* event);
    void open_pointer_menu(GtkWidget* anchor, GdkEventButton* event);
    void open_presentation_menu(GtkWidget* anchor, GdkEventButton* event);
    void commit_color_from_chooser();
    void update_color_button_css();
    GtkWidget* make_btn(const char* label, const char* tooltip, GCallback cb, gpointer data);
    GtkWidget* make_icon_btn(const char* icon_file,
                             const char* fallback_label,
                             const char* tooltip,
                             GCallback cb,
                             gpointer data,
                             const char* css_class = "tool-btn");
};

}  // namespace mint_ink