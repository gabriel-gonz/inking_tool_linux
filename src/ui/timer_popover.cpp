#include "ui/timer_popover.hpp"

#include <algorithm>
#include <utility>

namespace mint_ink {

void TimerPopover::init(GtkWidget* relative_to, ApplyCallback on_apply, std::function<void()> on_close) {
    reset();
    on_apply_ = std::move(on_apply);
    relative_to_ = relative_to;
    popup_.set_on_hide(std::move(on_close));

    GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_size_request(vbox, 420, -1);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 16);
    gtk_style_context_add_class(gtk_widget_get_style_context(vbox), "timer-config");

    // Asa visible para arrastrar el panel sin depender de la barra principal.
    GtkWidget* drag_handle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* drag_grip = gtk_label_new("⠿");
    gtk_style_context_add_class(gtk_widget_get_style_context(drag_grip), "drag-grip");
    gtk_widget_set_halign(drag_grip, GTK_ALIGN_START);
    GtkWidget* drag_hint = gtk_label_new("Arrastra para mover");
    gtk_style_context_add_class(gtk_widget_get_style_context(drag_hint), "drag-hint");
    gtk_widget_set_halign(drag_hint, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(drag_handle), drag_grip, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(drag_handle), drag_hint, FALSE, FALSE, 0);
    gtk_widget_set_tooltip_text(drag_handle, "Arrastra para mover este panel");
    gtk_box_pack_start(GTK_BOX(vbox), drag_handle, FALSE, FALSE, 0);

    GtkWidget* mode_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    mode_stopwatch_btn_ = gtk_radio_button_new_with_label(nullptr, "Cronómetro");
    mode_countdown_btn_ = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(mode_stopwatch_btn_), "Cuenta regresiva");
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(mode_stopwatch_btn_), FALSE);
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(mode_countdown_btn_), FALSE);
    gtk_box_pack_start(GTK_BOX(mode_box), mode_stopwatch_btn_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(mode_box), mode_countdown_btn_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), mode_box, FALSE, FALSE, 0);

    GtkWidget* presets_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    struct Preset { const char* label; uint32_t sec; };
    const Preset presets[] = {{"5m", 300}, {"15m", 900}, {"30m", 1800}, {"45m", 2700}};
    for (const auto& p : presets) {
        GtkWidget* btn = gtk_button_new_with_label(p.label);
        g_object_set_data(G_OBJECT(btn), "preset-sec", GUINT_TO_POINTER(p.sec));
        g_signal_connect(btn, "clicked", G_CALLBACK(+[](GtkWidget* w, gpointer user_data) {
            auto* self = static_cast<TimerPopover*>(user_data);
            const uint32_t sec = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(w), "preset-sec"));
            self->set_preset(sec);
        }), this);
        gtk_box_pack_start(GTK_BOX(presets_box), btn, TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(vbox), presets_box, FALSE, FALSE, 0);

    GtkWidget* custom_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(custom_box), gtk_label_new("Min:"), FALSE, FALSE, 0);
    spin_minutes_ = gtk_spin_button_new_with_range(0, 1440, 1);
    gtk_box_pack_start(GTK_BOX(custom_box), spin_minutes_, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(custom_box), gtk_label_new("Seg:"), FALSE, FALSE, 0);
    spin_seconds_ = gtk_spin_button_new_with_range(0, 59, 5);
    gtk_box_pack_start(GTK_BOX(custom_box), spin_seconds_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), custom_box, FALSE, FALSE, 0);

    GtkWidget* apply_btn = gtk_button_new_with_label("Aplicar");
    gtk_style_context_add_class(gtk_widget_get_style_context(apply_btn), "suggested-action");
    g_signal_connect(apply_btn, "clicked", G_CALLBACK(+[](GtkWidget*, gpointer user_data) {
        static_cast<TimerPopover*>(user_data)->apply_and_close();
    }), this);
    gtk_box_pack_start(GTK_BOX(vbox), apply_btn, FALSE, FALSE, 0);

    popup_.set_movable(true);
    popup_.init(vbox);
}

void TimerPopover::show(TimerMode current_mode, uint32_t current_duration_sec) {
    if (!relative_to_) {
        return;
    }
    if (current_mode == TimerMode::STOPWATCH) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mode_stopwatch_btn_), TRUE);
    } else {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mode_countdown_btn_), TRUE);
    }
    const uint32_t mins = current_duration_sec / 60;
    const uint32_t secs = current_duration_sec % 60;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin_minutes_), static_cast<double>(mins));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin_seconds_), static_cast<double>(secs));

    popup_.open(relative_to_, false);
}

void TimerPopover::hide() {
    popup_.hide();
}

void TimerPopover::reset() {
    popup_.destroy();
    relative_to_ = nullptr;
    mode_stopwatch_btn_ = nullptr;
    mode_countdown_btn_ = nullptr;
    spin_minutes_ = nullptr;
    spin_seconds_ = nullptr;
}

void TimerPopover::set_preset(uint32_t total_sec) {
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mode_countdown_btn_), TRUE);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin_minutes_), static_cast<double>(total_sec / 60));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin_seconds_), static_cast<double>(total_sec % 60));
    apply_and_close();
}

void TimerPopover::apply_and_close() {
    const bool is_countdown = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(mode_countdown_btn_)) == TRUE;
    const TimerMode mode = is_countdown ? TimerMode::COUNTDOWN : TimerMode::STOPWATCH;
    const int mins = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin_minutes_));
    const int secs = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin_seconds_));
    const uint32_t total = static_cast<uint32_t>(std::clamp(mins * 60 + secs, 10, 86400));

    popup_.hide();
    if (on_apply_) {
        on_apply_(mode, total);
    }
}

}  // namespace mint_ink
