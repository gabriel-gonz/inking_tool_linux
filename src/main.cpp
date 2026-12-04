#include "core/canvas_state.hpp"
#include "core/config_manager.hpp"
#include "core/path_sanitizer.hpp"
#include "core/timer_engine.hpp"
#include "graphics/cairo_renderer.hpp"
#include "ipc/dbus_controller.hpp"
#include "platform/x11/global_hotkeys.hpp"
#include "platform/x11/x11_input.hpp"
#include "platform/x11/x11_session.hpp"
#include "platform/x11/xrandr_monitor.hpp"
#include "ui/floating_toolbar.hpp"
#include "ui/timer_display.hpp"

#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <X11/keysym.h>
#include <gtk/gtk.h>
#include <libnotify/notify.h>

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>

namespace {

struct X11GSource {
    GSource base;
    GPollFD poll_fd;
    Display* dpy;
    std::function<void()> on_events;
};

gboolean x11_src_prepare(GSource* source, gint* timeout) {
    auto* src = reinterpret_cast<X11GSource*>(source);
    *timeout = -1;
    return XPending(src->dpy) > 0 ? TRUE : FALSE;
}

gboolean x11_src_check(GSource* source) {
    auto* src = reinterpret_cast<X11GSource*>(source);
    return (src->poll_fd.revents & G_IO_IN) || XPending(src->dpy) > 0 ? TRUE : FALSE;
}

gboolean x11_src_dispatch(GSource* source, GSourceFunc, gpointer) {
    auto* src = reinterpret_cast<X11GSource*>(source);
    if (src->on_events) {
        src->on_events();
    }
    return G_SOURCE_CONTINUE;
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--version") {
            std::cout << "mint-ink-toolbar " << MINT_INK_VERSION << "\n";
            return 0;
        }
    }

    gtk_init(&argc, &argv);
    notify_init("Mint Ink Toolbar");

    if (mint_ink::is_wayland_session()) {
        GtkWidget* dlg = gtk_message_dialog_new(
            nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "Mint Ink Toolbar requiere una sesión X11 / Xorg.\n\nSesión actual detectada: Wayland.");
        gtk_dialog_run(GTK_DIALOG(dlg));
        gtk_widget_destroy(dlg);
        notify_uninit();
        return 1;
    }

    mint_ink::ConfigManager config_mgr;
    auto load_res = config_mgr.load();
    mint_ink::AppConfig cfg = load_res.config;

    if (load_res.recovered_from_corruption) {
        NotifyNotification* notif = notify_notification_new(
            "Mint Ink Toolbar",
            load_res.message.c_str(),
            "dialog-warning");
        notify_notification_show(notif, nullptr);
        g_object_unref(notif);
    }

    mint_ink::CanvasState canvas(cfg);
    mint_ink::TimerEngine timer(cfg.timer);
    mint_ink::X11OverlaySession x11;
    mint_ink::X11InputHandler xi2;
    mint_ink::CairoRenderer renderer;
    mint_ink::GlobalHotkeys hotkeys;
    mint_ink::FloatingToolbar toolbar;
    mint_ink::TimerDisplay timer_hud;
    mint_ink::DBusController dbus;

    // Initialize UI first so we know toolbar coordinates & monitor
    guint timer_ui_source_id = 0;
    guint laser_anim_source_id = 0;
    bool pointer_is_down = false;
    double last_eraser_x = 0.0;
    double last_eraser_y = 0.0;
    bool quitting = false;

    auto redraw_canvas = [&]() {
        renderer.render(canvas, x11.compositor_active(), mint_ink::TimerEngine::monotonic_now_ms());
    };

    auto sync_overlay_interactivity = [&]() {
        const bool interactive = canvas.is_overlay_interactive();
        mint_ink::MonitorRect toolbar_hole{};
        const mint_ink::MonitorRect* toolbar_hole_ptr = nullptr;
        if (interactive) {
            const Window toolbar_win = toolbar.x11_window_id();
            if (toolbar_win != None) {
                toolbar_hole = x11.window_root_rect(toolbar_win);
                if (toolbar_hole.width > 0 && toolbar_hole.height > 0) {
                    toolbar_hole_ptr = &toolbar_hole;
                }
            }
        }
        x11.set_interactive(interactive, toolbar_hole_ptr);
        if (interactive) {
            x11.raise_window();
            toolbar.raise_window();
            x11.raise_external_window(toolbar.x11_window_id());
        }
        toolbar.sync_tool_state(canvas.active_tool(), canvas.backdrop_mode(), canvas.selected_color());
        redraw_canvas();
    };

    auto ensure_laser_loop = [&]() {
        if (laser_anim_source_id == 0 && !canvas.laser_points().empty()) {
            laser_anim_source_id = g_timeout_add(16, +[](gpointer data) -> gboolean {
                auto* fn = static_cast<std::function<gboolean()>*>(data);
                return (*fn)();
            }, new std::function<gboolean()>([&]() -> gboolean {
                canvas.prune_laser_points(mint_ink::TimerEngine::monotonic_now_ms());
                redraw_canvas();
                if (canvas.laser_points().empty()) {
                    laser_anim_source_id = 0;
                    return G_SOURCE_REMOVE;
                }
                return G_SOURCE_CONTINUE;
            }));
        }
    };

    auto sync_timer_ui = [&]() {
        const auto snap = timer.snapshot();
        toolbar.sync_timer_display(timer.formatted_display(), snap.status, snap.is_running, snap.is_visible);
        mint_ink::MonitorRect anchor{};
        const Window toolbar_window = toolbar.x11_window_id();
        if (toolbar_window != None) {
            anchor = x11.window_root_rect(toolbar_window);
        }
        timer_hud.sync(timer.formatted_display(), snap.status, snap.is_visible,
                       x11.current_monitor(), anchor);
    };

    auto ensure_timer_loop = [&]() {
        if (timer_ui_source_id == 0 && timer.is_running()) {
            timer_ui_source_id = g_timeout_add(100, +[](gpointer data) -> gboolean {
                auto* fn = static_cast<std::function<gboolean()>*>(data);
                return (*fn)();
            }, new std::function<gboolean()>([&]() -> gboolean {
                const auto evt = timer.tick();
                const auto snap = timer.snapshot();
                if (evt == mint_ink::TimerThresholdEvent::WARNING) {
                    dbus.emit_timer_threshold("WARNING", snap.display_ms);
                } else if (evt == mint_ink::TimerThresholdEvent::EXPIRED) {
                    dbus.emit_timer_threshold("EXPIRED", snap.display_ms);
                }
                sync_timer_ui();
                if (!timer.is_running()) {
                    timer_ui_source_id = 0;
                    return G_SOURCE_REMOVE;
                }
                return G_SOURCE_CONTINUE;
            }));
        }
    };

    auto relocate_overlay_to_toolbar_monitor = [&]() {
        int cx = 0, cy = 0;
        toolbar.center_position(cx, cy);
        const auto monitors = mint_ink::query_xrandr_monitors(x11.display());
        const auto target = mint_ink::monitor_containing_point(monitors, cx, cy);
        const auto prev = x11.current_monitor();
        if (target.width != prev.width || target.height != prev.height ||
            target.x != prev.x || target.y != prev.y) {
            if (prev.width > 0 && prev.height > 0 &&
                (target.width != prev.width || target.height != prev.height)) {
                canvas.scale_strokes(
                    static_cast<double>(target.width) / static_cast<double>(prev.width),
                    static_cast<double>(target.height) / static_cast<double>(prev.height));
            }
            canvas.set_active_monitor_id(target.name);
            x11.reposition(target);
            renderer.resize(target.width, target.height);
            redraw_canvas();
        }
    };

    auto do_export_snapshot = [&](const std::string& requested_path,
                                  std::string& err_name,
                                  std::string& err_msg) -> std::string {
        const char* home_env = std::getenv("HOME");
        const std::filesystem::path home_dir = (home_env && *home_env) ? home_env : ".";
        const auto now_t = std::time(nullptr);
        char fname[64]{};
        std::strftime(fname, sizeof(fname), "annotation_%Y%m%d_%H%M%S.png", std::localtime(&now_t));

        const auto sanitized = mint_ink::sanitize_export_path(
            requested_path, home_dir, cfg.ui.export_directory, fname);
        if (!sanitized.ok) {
            err_name = "org.mint.InkToolbar.Error.PermissionDenied";
            err_msg = sanitized.error_reason;
            return {};
        }

        std::error_code ec;
        std::filesystem::create_directories(sanitized.resolved_path.parent_path(), ec);

        toolbar.hide_for_snapshot(true);
        timer_hud.hide();
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(35000);

        const auto mon = x11.current_monitor();
        cairo_surface_t* desktop = x11.capture_root_rect(mon);
        toolbar.hide_for_snapshot(false);
        sync_timer_ui();

        std::string png_err;
        const bool ok = mint_ink::CairoRenderer::export_annotated_png(
            desktop, canvas, mon.width, mon.height, sanitized.resolved_path.string(), &png_err);
        if (desktop) {
            cairo_surface_destroy(desktop);
        }
        if (!ok) {
            err_name = "org.mint.InkToolbar.Error.DisplayUnavailable";
            err_msg = png_err;
            return {};
        }
        return sanitized.resolved_path.string();
    };

    auto quit_cleanly = [&]() {
        if (quitting) return;
        quitting = true;
        hotkeys.ungrab_all();
        (void)config_mgr.save(cfg);
        gtk_main_quit();
    };

    // Single-instance D-Bus check
    mint_ink::DBusHandlers dbus_handlers{};
    dbus_handlers.set_tool = [&](mint_ink::ToolType t) {
        canvas.set_tool(t);
        sync_overlay_interactivity();
        return true;
    };
    dbus_handlers.set_backdrop = [&](mint_ink::BackdropMode b) {
        canvas.set_backdrop(b);
        sync_overlay_interactivity();
        return true;
    };
    dbus_handlers.set_color = [&](const std::string& hex) {
        if (!canvas.set_color(hex)) return false;
        toolbar.sync_tool_state(canvas.active_tool(), canvas.backdrop_mode(), canvas.selected_color());
        return true;
    };
    dbus_handlers.clear_canvas = [&]() {
        const bool changed = canvas.clear_canvas();
        redraw_canvas();
        return changed;
    };
    dbus_handlers.undo = [&]() {
        const bool ok = canvas.undo();
        redraw_canvas();
        return ok;
    };
    dbus_handlers.export_snapshot = do_export_snapshot;
    dbus_handlers.timer_start = [&]() {
        timer.start();
        sync_timer_ui();
        ensure_timer_loop();
        return true;
    };
    dbus_handlers.timer_pause = [&]() {
        timer.pause();
        sync_timer_ui();
        return true;
    };
    dbus_handlers.timer_reset = [&]() {
        timer.reset();
        sync_timer_ui();
        return true;
    };
    dbus_handlers.timer_configure = [&](mint_ink::TimerMode m, uint32_t sec) {
        if (!timer.configure(m, sec)) return false;
        cfg.timer.default_mode = m;
        if (m == mint_ink::TimerMode::COUNTDOWN) cfg.timer.default_countdown_sec = sec;
        (void)config_mgr.save(cfg);
        toolbar.set_timer_config_values(m, sec);
        sync_timer_ui();
        return true;
    };
    dbus_handlers.get_timer_state = [&](std::string& mode, std::string& status, int64_t& display_ms, bool& running) {
        const auto snap = timer.snapshot();
        mode = mint_ink::to_string(snap.mode);
        status = mint_ink::to_string(snap.status);
        display_ms = snap.display_ms;
        running = snap.is_running;
    };
    dbus_handlers.raise_toolbar = [&]() {
        toolbar.show();
    };
    dbus_handlers.on_screen_locked = [&]() {
        canvas.cancel_active_stroke();
        canvas.set_tool(mint_ink::ToolType::PASSTHROUGH);
        hotkeys.ungrab_all();
        sync_overlay_interactivity();
    };

    if (!dbus.init_and_acquire_single_instance(dbus_handlers)) {
        mint_ink::DBusController::notify_existing_instance();
        notify_uninit();
        return 0;
    }

    mint_ink::ToolbarCallbacks ui_cbs{};
    ui_cbs.on_tool_selected = [&](mint_ink::ToolType t) {
        canvas.set_tool(t);
        sync_overlay_interactivity();
    };
    ui_cbs.on_backdrop_toggled = [&](mint_ink::BackdropMode b) {
        canvas.set_backdrop(b);
        sync_overlay_interactivity();
    };
    ui_cbs.on_color_selected = [&](const std::string& hex) {
        canvas.set_color(hex);
        toolbar.sync_tool_state(canvas.active_tool(), canvas.backdrop_mode(), canvas.selected_color());
    };
    ui_cbs.on_undo = [&]() {
        canvas.undo();
        redraw_canvas();
    };
    ui_cbs.on_redo = [&]() {
        canvas.redo();
        redraw_canvas();
    };
    ui_cbs.on_clear = [&]() {
        canvas.clear_canvas();
        redraw_canvas();
    };
    ui_cbs.on_prev_slide = [&]() {
        mint_ink::GlobalHotkeys::send_key_xtest(x11.display(), XK_Prior);
    };
    ui_cbs.on_next_slide = [&]() {
        mint_ink::GlobalHotkeys::send_key_xtest(x11.display(), XK_Next);
    };
    ui_cbs.on_snapshot = [&]() {
        std::string en, em;
        const std::string saved = do_export_snapshot("", en, em);
        if (!saved.empty()) {
            NotifyNotification* n = notify_notification_new(
                "Captura guardada", saved.c_str(), "camera-photo");
            notify_notification_show(n, nullptr);
            g_object_unref(n);
        }
    };
    ui_cbs.on_timer_toggle_start_pause = [&]() {
        timer.toggle_start_pause();
        sync_timer_ui();
        ensure_timer_loop();
    };
    ui_cbs.on_timer_reset = [&]() {
        timer.reset();
        sync_timer_ui();
    };
    ui_cbs.on_timer_configured = [&](mint_ink::TimerMode m, uint32_t sec) {
        timer.configure(m, sec);
        cfg.timer.default_mode = m;
        if (m == mint_ink::TimerMode::COUNTDOWN) cfg.timer.default_countdown_sec = sec;
        (void)config_mgr.save(cfg);
        sync_timer_ui();
    };
    ui_cbs.on_timer_visibility_changed = [&](bool visible) {
        timer.set_visible(visible);
        cfg.timer.visible_in_toolbar = visible;
        (void)config_mgr.save(cfg);
        sync_overlay_interactivity();
        sync_timer_ui();
    };
    ui_cbs.on_timer_config_visibility = [&](bool open) {
        timer_hud.set_suspended(open);
        if (!open) {
            sync_timer_ui();
        }
    };
    ui_cbs.on_orientation_changed = [&](mint_ink::Orientation ori) {
        cfg.ui.orientation = ori;
        (void)config_mgr.save(cfg);
        sync_overlay_interactivity();
        sync_timer_ui();
    };
    ui_cbs.on_collapsed_changed = [&](bool col) {
        cfg.ui.collapsed = col;
        (void)config_mgr.save(cfg);
        sync_overlay_interactivity();
        sync_timer_ui();
    };
    ui_cbs.on_moved = [&](int x, int y, int, int) {
        cfg.ui.toolbar_x = x;
        cfg.ui.toolbar_y = y;
        (void)config_mgr.save(cfg);
        relocate_overlay_to_toolbar_monitor();
        sync_overlay_interactivity();
        sync_timer_ui();
    };
    ui_cbs.on_quit = quit_cleanly;

    toolbar.init(cfg, ui_cbs);
    timer_hud.init();
    toolbar.show();

    int cx = 0, cy = 0;
    toolbar.center_position(cx, cy);
    Display* probe_dpy = XOpenDisplay(nullptr);
    const auto monitors = mint_ink::query_xrandr_monitors(probe_dpy);
    const auto initial_mon = mint_ink::monitor_containing_point(monitors, cx, cy);
    if (probe_dpy) XCloseDisplay(probe_dpy);

    std::string x11_err;
    if (!x11.init(initial_mon, &x11_err)) {
        GtkWidget* dlg = gtk_message_dialog_new(
            nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "%s", x11_err.c_str());
        gtk_dialog_run(GTK_DIALOG(dlg));
        gtk_widget_destroy(dlg);
        notify_uninit();
        return 1;
    }

    canvas.set_active_monitor_id(initial_mon.name);
    if (!renderer.init(x11.display(), x11.canvas_window(), x11.argb_visual(),
                       initial_mon.width, initial_mon.height)) {
        std::cerr << "Error inicializando CairoRenderer\n";
        return 1;
    }

    if (!x11.compositor_active()) {
        renderer.set_static_snapshot(x11.capture_root_rect(initial_mon));
    }

    xi2.init(x11.display(), x11.canvas_window(), [&](const mint_ink::PointerInputEvent& ev) {
        if (ev.type == mint_ink::PointerEventType::DEVICE_RESET) {
            if (pointer_is_down) {
                canvas.end_stroke();
                pointer_is_down = false;
                redraw_canvas();
            }
            return;
        }

        const auto tool = canvas.active_tool();
        if (tool == mint_ink::ToolType::LASER) {
            canvas.add_laser_point(ev.x, ev.y, ev.timestamp_ms);
            ensure_laser_loop();
            redraw_canvas();
            return;
        }

        if (tool == mint_ink::ToolType::ERASER_STROKE) {
            if (ev.type == mint_ink::PointerEventType::DOWN) {
                pointer_is_down = true;
                last_eraser_x = ev.x;
                last_eraser_y = ev.y;
                if (canvas.erase_strokes_along_segment(ev.x, ev.y, ev.x, ev.y) > 0) {
                    redraw_canvas();
                }
            } else if (ev.type == mint_ink::PointerEventType::MOVE && pointer_is_down) {
                if (canvas.erase_strokes_along_segment(last_eraser_x, last_eraser_y, ev.x, ev.y) > 0) {
                    redraw_canvas();
                }
                last_eraser_x = ev.x;
                last_eraser_y = ev.y;
            } else if (ev.type == mint_ink::PointerEventType::UP) {
                pointer_is_down = false;
            }
            return;
        }

        if (tool == mint_ink::ToolType::PEN || tool == mint_ink::ToolType::HIGHLIGHTER) {
            if (ev.type == mint_ink::PointerEventType::DOWN) {
                pointer_is_down = true;
                canvas.begin_stroke(ev.x, ev.y, ev.pressure, ev.timestamp_ms);
                redraw_canvas();
            } else if (ev.type == mint_ink::PointerEventType::MOVE && pointer_is_down) {
                canvas.append_stroke_point(ev.x, ev.y, ev.pressure, ev.timestamp_ms);
                redraw_canvas();
            } else if (ev.type == mint_ink::PointerEventType::UP && pointer_is_down) {
                pointer_is_down = false;
                canvas.end_stroke();
                redraw_canvas();
            }
        }
    });

    hotkeys.register_from_config(x11.display(), cfg.hotkeys, [&](mint_ink::HotkeyAction act) {
        switch (act) {
            case mint_ink::HotkeyAction::TOGGLE_OVERLAY:
                canvas.set_tool(canvas.active_tool() == mint_ink::ToolType::PASSTHROUGH
                                    ? mint_ink::ToolType::PEN
                                    : mint_ink::ToolType::PASSTHROUGH);
                sync_overlay_interactivity();
                break;
            case mint_ink::HotkeyAction::TOOL_PEN:
                canvas.set_tool(mint_ink::ToolType::PEN);
                sync_overlay_interactivity();
                break;
            case mint_ink::HotkeyAction::TOOL_HIGHLIGHTER:
                canvas.set_tool(mint_ink::ToolType::HIGHLIGHTER);
                sync_overlay_interactivity();
                break;
            case mint_ink::HotkeyAction::TOOL_LASER:
                canvas.set_tool(mint_ink::ToolType::LASER);
                sync_overlay_interactivity();
                break;
            case mint_ink::HotkeyAction::TOOL_ERASER:
                canvas.set_tool(mint_ink::ToolType::ERASER_STROKE);
                sync_overlay_interactivity();
                break;
            case mint_ink::HotkeyAction::CLEAR_CANVAS:
                canvas.clear_canvas();
                redraw_canvas();
                break;
            case mint_ink::HotkeyAction::UNDO:
                canvas.undo();
                redraw_canvas();
                break;
            case mint_ink::HotkeyAction::REDO:
                canvas.redo();
                redraw_canvas();
                break;
            case mint_ink::HotkeyAction::TIMER_TOGGLE_START_PAUSE:
                timer.toggle_start_pause();
                sync_timer_ui();
                ensure_timer_loop();
                break;
            case mint_ink::HotkeyAction::TIMER_RESET:
                timer.reset();
                sync_timer_ui();
                break;
        }
    });

    // Attach dedicated X11 Display* to GLib main loop
    static GSourceFuncs x11_funcs = {x11_src_prepare, x11_src_check, x11_src_dispatch, nullptr, nullptr, nullptr};
    auto* x11_src = reinterpret_cast<X11GSource*>(g_source_new(&x11_funcs, sizeof(X11GSource)));
    x11_src->dpy = x11.display();
    x11_src->poll_fd.fd = ConnectionNumber(x11.display());
    x11_src->poll_fd.events = G_IO_IN;
    x11_src->poll_fd.revents = 0;
    x11_src->on_events = [&]() {
        while (XPending(x11.display()) > 0) {
            XEvent ev{};
            XNextEvent(x11.display(), &ev);
            if (xi2.handle_event(ev)) {
                continue;
            }
            if (ev.type == KeyPress) {
                if (!hotkeys.handle_key_event(ev.xkey)) {
                    const KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Escape) {
                        canvas.set_tool(mint_ink::ToolType::PASSTHROUGH);
                        sync_overlay_interactivity();
                    } else if (ks == XK_e || ks == XK_E) {
                        canvas.clear_canvas();
                        redraw_canvas();
                    }
                }
            } else if (ev.type == Expose && ev.xexpose.count == 0) {
                redraw_canvas();
            } else if (ev.type == x11.xfixes_event_base() + XFixesSelectionNotify) {
                const bool was_active = x11.compositor_active();
                x11.refresh_compositor_state();
                const bool now_active = x11.compositor_active();
                if (was_active && !now_active) {
                    renderer.set_static_snapshot(x11.capture_root_rect(x11.current_monitor()));
                } else if (!was_active && now_active) {
                    renderer.clear_static_snapshot();
                }
                redraw_canvas();
            } else if (ev.type == x11.xrandr_event_base() + RRScreenChangeNotify) {
                XRRUpdateConfiguration(&ev);
                relocate_overlay_to_toolbar_monitor();
            }
        }
    };
    g_source_add_poll(reinterpret_cast<GSource*>(x11_src), &x11_src->poll_fd);
    g_source_attach(reinterpret_cast<GSource*>(x11_src), nullptr);

    sync_timer_ui();
    sync_overlay_interactivity();
    x11.raise_external_window(toolbar.x11_window_id());

    gtk_main();

    g_source_destroy(reinterpret_cast<GSource*>(x11_src));
    g_source_unref(reinterpret_cast<GSource*>(x11_src));
    dbus.shutdown();
    renderer.shutdown();
    x11.shutdown();
    notify_uninit();
    return 0;
}
