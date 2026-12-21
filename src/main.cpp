#include "core/canvas_state.hpp"
#include "core/config_manager.hpp"
#include "core/path_sanitizer.hpp"
#include "core/presentation_session.hpp"
#include "core/timer_engine.hpp"
#include "core/utf8_paths.hpp"
#include "core/visual_page_matcher.hpp"
#include "export/presentation_exporter.hpp"
#include "export/thumbnail_loader.hpp"
#include "graphics/cairo_renderer.hpp"
#include "platform/document_detector.hpp"
#ifndef _WIN32
#include "platform/onlyoffice/onlyoffice_save_adapter.hpp"
#include "platform/onlyoffice/onlyoffice_plugin_bridge.hpp"
#endif
#include "platform/user_dirs.hpp"
#include "ui/clipboard.hpp"
#include "ui/floating_toolbar.hpp"
#include "ui/timer_display.hpp"

#include <gtk/gtk.h>

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#include "ipc/win32_ipc_controller.hpp"
#include "platform/win32/global_hotkeys.hpp"
#include "platform/win32/win32_input.hpp"
#include "platform/win32/win32_monitor.hpp"
#include "platform/win32/win32_session.hpp"
#include <gdk/gdkwin32.h>
#include <shellapi.h>
#else
#include "ipc/dbus_controller.hpp"
#include "platform/x11/global_hotkeys.hpp"
#include "platform/x11/x11_input.hpp"
#include "platform/x11/x11_session.hpp"
#include "platform/x11/xrandr_monitor.hpp"
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <X11/keysym.h>
#include <libnotify/notify.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <memory>
#include <vector>

namespace {

void show_desktop_notification(const char* title, const char* body, const char* icon_name) {
#ifdef _WIN32
    (void)title;
    (void)body;
    (void)icon_name;
    // Opcional: integrar Shell_NotifyIconW con NIIF_INFO si se añade icono en bandeja
#else
    NotifyNotification* notif = notify_notification_new(title, body, icon_name);
    notify_notification_show(notif, nullptr);
    g_object_unref(notif);
#endif
}

#ifndef _WIN32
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
#endif

/**
 * @brief Región pendiente de repintado, en coordenadas del monitor.
 */
struct DamageRect {
    bool valid{false};
    double min_x{0.0};
    double min_y{0.0};
    double max_x{0.0};
    double max_y{0.0};

    void add(double cx, double cy, double radius) {
        add_box(cx - radius, cy - radius, cx + radius, cy + radius);
    }

    void add_box(const mint_ink::BoundingBox& box, double margin = 0.0) {
        add_box(box.min_x - margin, box.min_y - margin,
                box.max_x + margin, box.max_y + margin);
    }

    void add_box(double x0, double y0, double x1, double y1) {
        if (!valid) {
            min_x = x0;
            min_y = y0;
            max_x = x1;
            max_y = y1;
            valid = true;
            return;
        }
        min_x = std::min(min_x, x0);
        min_y = std::min(min_y, y0);
        max_x = std::max(max_x, x1);
        max_y = std::max(max_y, y1);
    }

    void clear() { valid = false; }
};

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--version") {
            std::cout << "mint-ink-toolbar " << MINT_INK_VERSION << "\n";
            return 0;
        }
    }

#ifdef _WIN32
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif

    gtk_init(&argc, &argv);
#ifndef _WIN32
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
#endif

    mint_ink::ConfigManager config_mgr;
    auto load_res = config_mgr.load();
    mint_ink::AppConfig cfg = load_res.config;

    if (load_res.recovered_from_corruption) {
        show_desktop_notification("Mint Ink Toolbar", load_res.message.c_str(), "dialog-warning");
    }

    mint_ink::CanvasState canvas(cfg);
    mint_ink::TimerEngine timer(cfg.timer);
    mint_ink::CairoRenderer renderer;
    mint_ink::GlobalHotkeys hotkeys;
    mint_ink::FloatingToolbar toolbar;
    mint_ink::TimerDisplay timer_hud;

#ifdef _WIN32
    mint_ink::Win32OverlaySession platform_session;
    mint_ink::Win32InputHandler pointer_input;
    mint_ink::Win32IpcController ipc;
#else
    mint_ink::X11OverlaySession platform_session;
    mint_ink::X11InputHandler pointer_input;
    mint_ink::DBusController ipc;
#endif

    guint timer_ui_source_id = 0;
    guint laser_anim_source_id = 0;
    guint redraw_source_id = 0;
    bool pointer_is_down = false;
    double last_pen_x = 0.0;
    double last_pen_y = 0.0;
    double last_eraser_x = 0.0;
    double last_eraser_y = 0.0;
    bool quitting = false;
    bool last_snapshot_copied = false;
    DamageRect pending_damage;
    mint_ink::BoundingBox laser_prev_damage{};
    bool laser_prev_damage_valid = false;
    mint_ink::PresentationSession presentation;
    mint_ink::VisualPageMatcher page_matcher;
    bool detected_document_available = false;
    bool detected_document_path_valid = false;
    bool detected_document_is_deckcraft = false;
    std::string detected_document_path;
    mint_ink::DocumentFormat detected_document_format = mint_ink::DocumentFormat::UNKNOWN;
    std::string detected_document_name;
    bool presentation_mode_active = false;
    mint_ink::FocusedApp presentation_mode_app = mint_ink::FocusedApp::OTHER;
    bool new_slide_in_progress = false;
    gint64 visual_match_suspended_until_ms = 0;
#ifndef _WIN32
    bool onlyoffice_plugin_event_received = false;
#endif

    auto visual_match_suspended = [&]() {
        return mint_ink::TimerEngine::monotonic_now_ms() < visual_match_suspended_until_ms;
    };

    auto flush_pending_redraw = [&]() {
        if (!pending_damage.valid) {
            return;
        }
        const auto mon = platform_session.current_monitor();
        const int x0 = std::clamp(static_cast<int>(std::floor(pending_damage.min_x)), 0, mon.width);
        const int y0 = std::clamp(static_cast<int>(std::floor(pending_damage.min_y)), 0, mon.height);
        const int x1 = std::clamp(static_cast<int>(std::ceil(pending_damage.max_x)), 0, mon.width);
        const int y1 = std::clamp(static_cast<int>(std::ceil(pending_damage.max_y)), 0, mon.height);
        pending_damage.clear();
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        renderer.render_region(canvas, platform_session.compositor_active(),
                               mint_ink::TimerEngine::monotonic_now_ms(),
                               x0, y0, x1 - x0, y1 - y0);
    };

    // Agrupa los eventos de puntero y repinta como mucho una vez cada pocos
    // milisegundos. Así el dibujo no acumula retraso si el dispositivo envía
    // eventos más rápido de lo que el servidor gráfico puede presentarlos.
    auto schedule_redraw = [&]() {
        if (!pending_damage.valid || redraw_source_id != 0) {
            return;
        }
        redraw_source_id = g_timeout_add_full(
            G_PRIORITY_DEFAULT, 6,
            +[](gpointer data) -> gboolean {
                return (*static_cast<std::function<gboolean()>*>(data))();
            },
            new std::function<gboolean()>([&]() -> gboolean {
                redraw_source_id = 0;
                flush_pending_redraw();
                return G_SOURCE_REMOVE;
            }),
            +[](gpointer data) {
                delete static_cast<std::function<gboolean()>*>(data);
            });
    };

    auto redraw_canvas = [&]() {
        if (redraw_source_id != 0) {
            g_source_remove(redraw_source_id);
            redraw_source_id = 0;
        }
        pending_damage.clear();
        renderer.render(canvas, platform_session.compositor_active(),
                        mint_ink::TimerEngine::monotonic_now_ms());
    };

    auto laser_bounds = [&](bool& valid, mint_ink::BoundingBox& box) {
        valid = false;
        for (const auto& pt : canvas.laser_points()) {
            if (!valid) {
                box = mint_ink::BoundingBox{pt.x, pt.y, pt.x, pt.y};
                valid = true;
            } else {
                box.min_x = std::min(box.min_x, pt.x);
                box.min_y = std::min(box.min_y, pt.y);
                box.max_x = std::max(box.max_x, pt.x);
                box.max_y = std::max(box.max_y, pt.y);
            }
        }
        if (valid) {
            box.min_x -= 24.0;
            box.min_y -= 24.0;
            box.max_x += 24.0;
            box.max_y += 24.0;
        }
    };

    auto sync_overlay_interactivity = [&]() {
        const bool interactive = canvas.is_overlay_interactive();
        mint_ink::MonitorRect toolbar_hole{};
        const mint_ink::MonitorRect* toolbar_hole_ptr = nullptr;
        if (interactive) {
            const auto toolbar_win = toolbar.native_window_id();
            if (toolbar_win != 0) {
                toolbar_hole = platform_session.window_root_rect(toolbar_win);
                if (toolbar_hole.width > 0 && toolbar_hole.height > 0) {
                    toolbar_hole_ptr = &toolbar_hole;
                }
            }
        }
        platform_session.set_interactive(interactive, toolbar_hole_ptr);
        if (interactive) {
            platform_session.raise_window();
        }
        // La barra debe quedar siempre por encima del canvas; si no, el overlay
        // puede interceptar los clics de sus propios botones al cambiar de herramienta.
        toolbar.raise_window();
        platform_session.raise_external_window(toolbar.native_window_id());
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
                bool current_valid = false;
                mint_ink::BoundingBox current{};
                laser_bounds(current_valid, current);
                if (laser_prev_damage_valid) {
                    pending_damage.add_box(laser_prev_damage);
                }
                if (current_valid) {
                    pending_damage.add_box(current);
                }
                laser_prev_damage = current;
                laser_prev_damage_valid = current_valid;
                schedule_redraw();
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
        const auto toolbar_window = toolbar.native_window_id();
        if (toolbar_window != 0) {
            anchor = platform_session.window_root_rect(toolbar_window);
        }
        timer_hud.sync(timer.formatted_display(), snap.status, snap.is_visible,
                       platform_session.current_monitor(), anchor);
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
                    ipc.emit_timer_threshold("WARNING", snap.display_ms);
                } else if (evt == mint_ink::TimerThresholdEvent::EXPIRED) {
                    ipc.emit_timer_threshold("EXPIRED", snap.display_ms);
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
#ifdef _WIN32
        const auto monitors = mint_ink::query_win32_monitors();
#else
        const auto monitors = mint_ink::query_xrandr_monitors(platform_session.display());
#endif
        const auto target = mint_ink::monitor_containing_point(monitors, cx, cy);
        const auto prev = platform_session.current_monitor();
        if (target.width != prev.width || target.height != prev.height ||
            target.x != prev.x || target.y != prev.y) {
            if (prev.width > 0 && prev.height > 0 &&
                (target.width != prev.width || target.height != prev.height)) {
                canvas.scale_strokes(
                    static_cast<double>(target.width) / static_cast<double>(prev.width),
                    static_cast<double>(target.height) / static_cast<double>(prev.height));
            }
            canvas.set_active_monitor_id(target.name);
            platform_session.reposition(target);
            renderer.resize(target.width, target.height);
            redraw_canvas();
        }
    };

    auto do_export_snapshot = [&](const std::string& requested_path,
                                  std::string& err_name,
                                  std::string& err_msg) -> std::string {
        const std::filesystem::path home_dir = mint_ink::user_home_directory();
        const auto now_t = std::time(nullptr);
        char fname[64]{};
        std::strftime(fname, sizeof(fname), "annotation_%Y%m%d_%H%M%S.png", std::localtime(&now_t));

        const std::filesystem::path pictures = mint_ink::pictures_directory();
        const std::filesystem::path export_dir =
            cfg.ui.export_directory.empty()
                ? mint_ink::default_export_directory()
                : mint_ink::path_from_utf8(cfg.ui.export_directory);
        const std::filesystem::path requested =
            requested_path.empty() ? std::filesystem::path{} : mint_ink::path_from_utf8(requested_path);

        const auto sanitized = mint_ink::sanitize_export_path(
            requested, home_dir, export_dir, fname, pictures);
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

        const auto mon = platform_session.current_monitor();
        cairo_surface_t* desktop = platform_session.capture_root_rect(mon);
        toolbar.hide_for_snapshot(false);
        sync_timer_ui();

        std::vector<unsigned char> png;
        std::string png_err;
        const bool ok = mint_ink::CairoRenderer::export_annotated_png(
            desktop, canvas, mon.width, mon.height, sanitized.resolved_path, &png, &png_err);
        if (desktop) {
            cairo_surface_destroy(desktop);
        }
        if (!ok) {
            err_name = "org.mint.InkToolbar.Error.DisplayUnavailable";
            err_msg = png_err;
            return {};
        }

        std::string clipboard_err;
        last_snapshot_copied = mint_ink::copy_png_to_clipboard(png, &clipboard_err);
        if (!last_snapshot_copied) {
            std::cerr << "Mint Ink Toolbar: no se pudo copiar la captura al portapapeles: "
                      << clipboard_err << "\n";
        }

        return mint_ink::path_to_utf8(sanitized.resolved_path);
    };

    auto quit_cleanly = [&]() {
        if (quitting) return;
        quitting = true;
        hotkeys.ungrab_all();
        (void)config_mgr.save(cfg);
        gtk_main_quit();
    };

    mint_ink::DBusHandlers ipc_handlers{};
    ipc_handlers.set_tool = [&](mint_ink::ToolType t) {
        canvas.set_tool(t);
        sync_overlay_interactivity();
        return true;
    };
    ipc_handlers.set_backdrop = [&](mint_ink::BackdropMode b) {
        canvas.set_backdrop(b);
        sync_overlay_interactivity();
        return true;
    };
    ipc_handlers.set_color = [&](const std::string& hex) {
        if (!canvas.set_color(hex)) return false;
        toolbar.sync_tool_state(canvas.active_tool(), canvas.backdrop_mode(), canvas.selected_color());
        return true;
    };
    ipc_handlers.clear_canvas = [&]() {
        const bool changed = canvas.clear_canvas();
        redraw_canvas();
        return changed;
    };
    ipc_handlers.undo = [&]() {
        const bool ok = canvas.undo();
        redraw_canvas();
        return ok;
    };
    ipc_handlers.export_snapshot = do_export_snapshot;
    ipc_handlers.timer_start = [&]() {
        timer.start();
        sync_timer_ui();
        ensure_timer_loop();
        return true;
    };
    ipc_handlers.timer_pause = [&]() {
        timer.pause();
        sync_timer_ui();
        return true;
    };
    ipc_handlers.timer_reset = [&]() {
        timer.reset();
        sync_timer_ui();
        return true;
    };
    ipc_handlers.timer_configure = [&](mint_ink::TimerMode m, uint32_t sec) {
        if (!timer.configure(m, sec)) return false;
        cfg.timer.default_mode = m;
        if (m == mint_ink::TimerMode::COUNTDOWN) cfg.timer.default_countdown_sec = sec;
        (void)config_mgr.save(cfg);
        toolbar.set_timer_config_values(m, sec);
        sync_timer_ui();
        return true;
    };
    ipc_handlers.get_timer_state = [&](std::string& mode, std::string& status, int64_t& display_ms, bool& running) {
        const auto snap = timer.snapshot();
        mode = mint_ink::to_string(snap.mode);
        status = mint_ink::to_string(snap.status);
        display_ms = snap.display_ms;
        running = snap.is_running;
    };
    ipc_handlers.raise_toolbar = [&]() {
        toolbar.show();
    };
    ipc_handlers.on_screen_locked = [&]() {
        canvas.cancel_active_stroke();
        canvas.set_tool(mint_ink::ToolType::PASSTHROUGH);
        hotkeys.ungrab_all();
        sync_overlay_interactivity();
    };

    if (!ipc.init_and_acquire_single_instance(ipc_handlers)) {
#ifdef _WIN32
        mint_ink::Win32IpcController::notify_existing_instance();
#else
        mint_ink::DBusController::notify_existing_instance();
        notify_uninit();
#endif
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
    auto is_pptx_document = [&]() {
        if (detected_document_available) {
            return detected_document_format == mint_ink::DocumentFormat::PPTX;
        }
        return presentation.has_document() &&
               presentation.document().format == mint_ink::DocumentFormat::PPTX;
    };
    auto current_document_name = [&]() {
        if (detected_document_available && !detected_document_name.empty()) {
            return detected_document_name;
        }
        return presentation.document().display_name;
    };
    auto reset_presentation_mode = [&]() {
        if (!presentation_mode_active || new_slide_in_progress) return;
        presentation_mode_active = false;
        presentation_mode_app = mint_ink::FocusedApp::OTHER;
        toolbar.sync_presentation_mode(false);
    };
    auto detect_and_sync_presentation = [&](bool run_visual_match) {
#ifdef _WIN32
        auto detected = mint_ink::DocumentDetector::detect_visible_document(
            platform_session.canvas_window(), toolbar.native_window_id());
#else
        auto detected = mint_ink::DocumentDetector::detect_visible_document(
            platform_session.display(), platform_session.canvas_window(), toolbar.native_window_id());
#endif
        if (!detected.has_value()) {
            detected_document_available = false;
            detected_document_path_valid = false;
            detected_document_is_deckcraft = false;
            detected_document_path.clear();
            detected_document_format = mint_ink::DocumentFormat::UNKNOWN;
            detected_document_name.clear();
            if (!presentation.has_document()) {
                reset_presentation_mode();
            }
            toolbar.sync_presentation_status(
                presentation.has_document(),
                is_pptx_document(),
                current_document_name(),
                presentation.current_page(),
                presentation.total_pages());
            return;
        }

        detected_document_available = true;
        detected_document_path_valid = detected->valid();
#ifndef _WIN32
        std::string detected_identity = detected->window_title;
        std::transform(detected_identity.begin(), detected_identity.end(),
                       detected_identity.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        detected_document_is_deckcraft =
            detected_identity.find("deckcraft") != std::string::npos ||
            mint_ink::GlobalHotkeys::detect_focused_app(platform_session.display()) ==
                mint_ink::FocusedApp::DECKCRAFT ||
            presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT;
#else
        detected_document_is_deckcraft = false;
#endif
        detected_document_path = detected->file_path;
        detected_document_format = detected->format;
        detected_document_name = detected->display_name;
        if (!detected_document_path_valid) {
            std::cerr << "Mint Ink Toolbar: Deck/editor detectado pero no se pudo confirmar "
                         "la ruta del PPTX/PDF activo; se bloqueará el guardado para evitar "
                         "exportar en una presentación anterior. Título: "
                      << detected->window_title << "\\n";
        }

        const auto mon = platform_session.current_monitor();
        const int rx = std::max(0, detected->win_x - mon.x);
        const int ry = std::max(0, detected->win_y - mon.y);
        const int rw = detected->win_w > 0 ? std::min(detected->win_w, mon.width - rx) : mon.width;
        const int rh = detected->win_h > 0 ? std::min(detected->win_h, mon.height - ry) : mon.height;

        const bool is_new_doc = presentation.set_document(
            *detected, canvas, mon.width, mon.height, rx, ry, rw, rh);

        // Keep the visual page indexer synchronized when the same PPTX path
        // is rewritten/reopened with a different slide sequence. The old
        // implementation refreshed thumbnails only when the path changed,
        // allowing stale page indices (e.g. page 5) to survive a 2-slide file.
        static std::string indexed_document_path;
        static std::uintmax_t indexed_document_size = 0;
        static std::filesystem::file_time_type indexed_document_mtime{};
        bool document_content_changed = false;
        if (detected->valid()) {
            std::error_code fingerprint_ec;
            const auto file_size = std::filesystem::file_size(
                detected->file_path, fingerprint_ec);
            const auto file_mtime = fingerprint_ec
                ? std::filesystem::file_time_type{}
                : std::filesystem::last_write_time(detected->file_path, fingerprint_ec);
            if (!fingerprint_ec) {
                document_content_changed =
                    indexed_document_path != detected->file_path ||
                    indexed_document_size != file_size ||
                    indexed_document_mtime != file_mtime;
                indexed_document_path = detected->file_path;
                indexed_document_size = file_size;
                indexed_document_mtime = file_mtime;
            }
        }

        if (is_new_doc) reset_presentation_mode();
        if (is_new_doc || document_content_changed) {
            std::vector<mint_ink::GrayThumbnail> thumbs;
            std::string thumbnail_error;
            if (mint_ink::ThumbnailLoader::load_thumbnails(
                    *detected, thumbs, &thumbnail_error) && !thumbs.empty()) {
                page_matcher.set_thumbnails(std::move(thumbs));
                if (is_new_doc) {
                    presentation.set_total_pages(page_matcher.page_count());
                } else {
                    presentation.reconcile_total_pages(page_matcher.page_count(), canvas);
                    redraw_canvas();
                }
                std::cerr << "Mint Ink: secuencia de diapositivas actualizada: "
                          << page_matcher.page_count() << " páginas en "
                          << detected->display_name << "\\n";
            } else if (is_new_doc) {
                page_matcher.clear();
                std::cerr << "Mint Ink: no se pudieron cargar miniaturas: "
                          << thumbnail_error << "\\n";
            } else {
                // No conservar un matcher de una versión anterior del archivo:
                // sus índices podrían asignar trazos a otra diapositiva.
                page_matcher.clear();
                std::cerr << "Mint Ink: no se pudo refrescar la secuencia del PPTX modificado: "
                          << thumbnail_error << "\\n";
            }
        }

#ifndef _WIN32
        // DeckCraft proporciona la selección exacta mediante su API nativa.
        // No usar comparación visual en esta aplicación: una miniatura ausente
        // o una transición de renderizado puede devolver una diapositiva errónea.
        std::string detected_title_lower = detected->window_title;
        std::transform(detected_title_lower.begin(), detected_title_lower.end(),
                       detected_title_lower.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        const bool is_deckcraft =
            detected_title_lower.find("deckcraft") != std::string::npos ||
            presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT ||
            mint_ink::GlobalHotkeys::detect_focused_app(platform_session.display()) ==
                mint_ink::FocusedApp::DECKCRAFT;
        if (is_deckcraft && detected_document_path_valid &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            int native_page = 0;
            int native_total = 0;
            std::vector<std::string> native_slide_ids;
            if (mint_ink::DocumentDetector::get_deckcraft_selection(
                    presentation.document().file_path, &native_page, &native_total,
                    &native_slide_ids)) {
                const int previous_page = presentation.current_page();
                const bool presentation_changed = presentation.switch_page_from_host(
                    native_page, native_slide_ids, canvas, mon.width, mon.height,
                    rx, ry, rw, rh);
                if (presentation_changed || native_page != previous_page) redraw_canvas();
            }
        } else
#endif
        if (run_visual_match && !visual_match_suspended() &&
            page_matcher.page_count() > 0 && rw > 20 && rh > 20) {
#ifndef _WIN32
            // Once the official plugin has reported a slide, its native event
            // becomes authoritative. Visual matching remains a fallback only
            // until the first plugin event is received.
            std::string title_for_plugin = detected->window_title;
            std::transform(title_for_plugin.begin(), title_for_plugin.end(),
                           title_for_plugin.begin(), [](unsigned char ch) {
                               return static_cast<char>(std::tolower(ch));
                           });
            const bool is_onlyoffice_window =
                title_for_plugin.find("onlyoffice") != std::string::npos ||
                title_for_plugin.find("desktopeditors") != std::string::npos;
            if (is_onlyoffice_window && onlyoffice_plugin_event_received) {
                toolbar.sync_presentation_status(
                    true, is_pptx_document(), current_document_name(),
                    presentation.current_page(), presentation.total_pages());
                return;
            }
#endif
            const std::string identity = detected->window_title;
            std::string identity_lower = identity;
            std::transform(identity_lower.begin(), identity_lower.end(),
                           identity_lower.begin(), [](unsigned char ch) {
                               return static_cast<char>(std::tolower(ch));
                           });
            const bool is_onlyoffice =
                identity_lower.find("onlyoffice") != std::string::npos ||
                identity_lower.find("desktopeditors") != std::string::npos;

            // La geometría adaptativa se usa solo para ONLYOFFICE.
            // Las demás aplicaciones conservan la comparación de ventana anterior.
            const mint_ink::MonitorRect capture_rect{
                mon.name, mon.x + rx, mon.y + ry, rw, rh, mon.primary};
            cairo_surface_t* capture = platform_session.capture_root_rect(capture_rect);
            if (capture) {
                cairo_surface_flush(capture);
                const auto* pixels = cairo_image_surface_get_data(capture);
                const int capture_w = cairo_image_surface_get_width(capture);
                const int capture_h = cairo_image_surface_get_height(capture);
                const int stride = cairo_image_surface_get_stride(capture);
                std::optional<int> matched;
                if (is_onlyoffice) {
                    matched = page_matcher.match_page_in_capture(
                        pixels, capture_w, capture_h, stride);
                } else {
                    const auto thumb = mint_ink::VisualPageMatcher::downsample_bgra(
                        pixels, capture_w, capture_h, stride);
                    matched = page_matcher.match_page(thumb);
                }
                cairo_surface_destroy(capture);

                if (matched && *matched != presentation.current_page()) {
                    std::cerr << "Mint Ink: cambio visual de diapositiva "
                              << presentation.current_page() << " -> " << *matched << "\n";
                    presentation.switch_page(
                        *matched, canvas, mon.width, mon.height, rx, ry, rw, rh);
                    redraw_canvas();
                }
            }
        }

        toolbar.sync_presentation_status(
            true, is_pptx_document(), current_document_name(),
            presentation.current_page(), presentation.total_pages());
    };

    auto schedule_presentation_resync = [&]() {
        // Reintentar mientras exista un trazo activo: no descartar el cambio
        // de diapositiva por una coincidencia temporal con pointer-down/move.
        struct ResyncTask {
            mint_ink::CanvasState* canvas{nullptr};
            std::function<void()> callback;
            int attempts{0};
        };
        auto* task = new ResyncTask{&canvas, [&]() {
            detect_and_sync_presentation(true);
        }, 0};
        g_timeout_add(180, +[](gpointer data) -> gboolean {
            auto* pending = static_cast<ResyncTask*>(data);
            if (pending->canvas && pending->canvas->active_stroke().has_value() &&
                pending->attempts++ < 12) {
                return G_SOURCE_CONTINUE;
            }
            pending->callback();
            delete pending;
            return G_SOURCE_REMOVE;
        }, task);
    };

    ui_cbs.on_prev_slide = [&]() {
        if (new_slide_in_progress) return;
#ifdef _WIN32
        mint_ink::GlobalHotkeys::send_virtual_key(VK_PRIOR);
#else
        mint_ink::GlobalHotkeys::send_key_xtest(platform_session.display(), XK_Prior);
#endif
        if (presentation.has_document()) {
            const auto mon = platform_session.current_monitor();
            if (page_matcher.page_count() == 0) {
                const auto& doc = presentation.document();
                const int rx = std::max(0, doc.win_x - mon.x);
                const int ry = std::max(0, doc.win_y - mon.y);
                const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
                const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
                presentation.switch_page(presentation.current_page() - 1, canvas,
                                         mon.width, mon.height, rx, ry, rw, rh);
                toolbar.sync_presentation_status(true, is_pptx_document(), doc.display_name,
                                                 presentation.current_page(),
                                                 presentation.total_pages());
                redraw_canvas();
            } else {
                schedule_presentation_resync();
            }
        }
    };
    ui_cbs.on_next_slide = [&]() {
        if (new_slide_in_progress) return;
#ifdef _WIN32
        mint_ink::GlobalHotkeys::send_virtual_key(VK_NEXT);
#else
        mint_ink::GlobalHotkeys::send_key_xtest(platform_session.display(), XK_Next);
#endif
        if (presentation.has_document()) {
            const auto mon = platform_session.current_monitor();
            if (page_matcher.page_count() == 0) {
                const auto& doc = presentation.document();
                const int rx = std::max(0, doc.win_x - mon.x);
                const int ry = std::max(0, doc.win_y - mon.y);
                const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
                const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
                presentation.switch_page(presentation.current_page() + 1, canvas,
                                         mon.width, mon.height, rx, ry, rw, rh);
                toolbar.sync_presentation_status(true, is_pptx_document(), doc.display_name,
                                                 presentation.current_page(),
                                                 presentation.total_pages());
                redraw_canvas();
            } else {
                schedule_presentation_resync();
            }
        }
    };
    auto focused_app = [&]() -> mint_ink::FocusedApp {
#ifdef _WIN32
        return mint_ink::GlobalHotkeys::detect_focused_app();
#else
        return mint_ink::GlobalHotkeys::detect_focused_app(platform_session.display());
#endif
    };

    // Sincroniza la diapositiva de DeckCraft justo antes de iniciar una
    // operación de tinta. Así el canvas anterior se guarda en su página y
    // el nuevo trazo nunca se etiqueta con un índice desactualizado.
    auto sync_deckcraft_selection_before_ink = [&]() -> bool {
#ifndef _WIN32
        // No consultar document() hasta confirmar que la sesión sigue activa.
        if (!presentation.has_document()) return true;

        std::string session_title_lower = presentation.document().window_title;
        std::transform(session_title_lower.begin(), session_title_lower.end(),
                       session_title_lower.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        const bool is_deckcraft_session =
            detected_document_is_deckcraft ||
            session_title_lower.find("deckcraft") != std::string::npos ||
            presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT ||
            focused_app() == mint_ink::FocusedApp::DECKCRAFT;
        if (!is_deckcraft_session ||
            presentation.document().format != mint_ink::DocumentFormat::PPTX ||
            !detected_document_path_valid ||
            presentation.document().file_path != detected_document_path) {
            return true;
        }

        int native_page = 0;
        int native_total = 0;
        std::vector<std::string> native_slide_ids;
        if (!mint_ink::DocumentDetector::get_deckcraft_selection(
                presentation.document().file_path, &native_page, &native_total,
                &native_slide_ids)) {
            std::cerr << "Mint Ink Toolbar: no se pudo confirmar la diapositiva activa de DeckCraft; "
                         "se canceló el inicio del trazo para evitar asignarlo a otra página.\\n";
            show_desktop_notification(
                "No se pudo identificar la diapositiva",
                "DeckCraft no confirmó la selección actual. Vuelve a intentarlo cuando la diapositiva esté activa.",
                "dialog-warning");
            return false;
        }

        const int previous_page = presentation.current_page();
        const auto mon = platform_session.current_monitor();
        const auto& doc = presentation.document();
        const int rx = std::max(0, doc.win_x - mon.x);
        const int ry = std::max(0, doc.win_y - mon.y);
        const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
        const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
        const bool presentation_changed = presentation.switch_page_from_host(
            native_page, native_slide_ids, canvas, mon.width, mon.height,
            rx, ry, rw, rh);
        toolbar.sync_presentation_status(
            true, true, doc.display_name, presentation.current_page(),
            presentation.total_pages());
        if (presentation_changed || native_page != previous_page) redraw_canvas();
#endif
        return true;
    };
    auto send_shortcut = [&](const char* windows_combo, const char* x11_combo) {
#ifdef _WIN32
        (void)x11_combo;
        mint_ink::GlobalHotkeys::send_key_combo(windows_combo);
#else
        (void)windows_combo;
        mint_ink::GlobalHotkeys::send_combo_xtest(platform_session.display(), x11_combo);
#endif
    };
    auto send_new_slide_shortcut = [&]() {
        send_shortcut("Control+M", "Control+m");
    };
    auto send_new_page_shortcut = [&]() {
        send_shortcut("Control+Return", "Control+Return");
    };
    auto send_deckcraft_new_page_shortcut = [&]() {
        send_shortcut("Control+Shift+N", "Control+Shift+n");
    };
    auto send_next_slide_key = [&]() {
#ifdef _WIN32
        mint_ink::GlobalHotkeys::send_virtual_key(VK_NEXT);
#else
        mint_ink::GlobalHotkeys::send_key_xtest(platform_session.display(), XK_Next);
#endif
    };

    ui_cbs.on_start_presentation = [&](bool from_current_slide) {
        if (new_slide_in_progress) return;
        const mint_ink::FocusedApp app = focused_app();
        if (!mint_ink::supports_presentation_mode(app)) {
            show_desktop_notification(
                "Modo presentación",
                "Enfoca PowerPoint, OnlyOffice, LibreOffice Impress o DeckCraft para iniciar o salir de la presentación.",
                "dialog-warning");
            return;
        }
        if (presentation_mode_active && app == presentation_mode_app) {
            send_shortcut("Escape", "Escape");
            presentation_mode_active = false;
            presentation_mode_app = mint_ink::FocusedApp::OTHER;
            toolbar.sync_presentation_mode(false);
            return;
        }
        // Si el foco cambió de aplicación, se inicia la presentación en la nueva.
        presentation_mode_active = true;
        presentation_mode_app = app;
        const char* shortcut =
            mint_ink::presentation_start_shortcut(app, from_current_slide);
        send_shortcut(shortcut, shortcut);
        toolbar.sync_presentation_mode(true);
    };

    auto run_later = [](guint ms, std::function<void()> task) {
        g_timeout_add(ms, +[](gpointer data) -> gboolean {
            auto* fn = static_cast<std::function<void()>*>(data);
            (*fn)();
            delete fn;
            return G_SOURCE_REMOVE;
        }, new std::function<void()>(std::move(task)));
    };

    // OnlyOffice no tiene atajo "desde la diapositiva actual": se entra desde
    // la primera con Ctrl+F5 y se avanza hasta la recién insertada.
    std::function<void(int)> advance_presentation_slides = [&](int remaining) {
        if (remaining <= 0) {
            new_slide_in_progress = false;
            visual_match_suspended_until_ms =
                mint_ink::TimerEngine::monotonic_now_ms() + 1500;
            toolbar.sync_presentation_mode(true);
            return;
        }
        send_next_slide_key();
        run_later(150, [&advance_presentation_slides, remaining]() {
            advance_presentation_slides(remaining - 1);
        });
    };

    // En plena presentación el editor no recibe "nueva diapositiva": hay que
    // salir, crearla y volver a presentar en la posición de la nueva.
    auto create_slide = [&]() {
        if (new_slide_in_progress) return;
        mint_ink::FocusedApp app = focused_app();
        // A pantalla completa algunas apps cambian de título/clase; si no se
        // reconoce ninguna, conservamos la app en que se inició la presentación.
        if (app == mint_ink::FocusedApp::OTHER && presentation_mode_active) {
            app = presentation_mode_app;
        }
        const auto create = [&, app]() {
            if (app == mint_ink::FocusedApp::DECKCRAFT) {
                send_deckcraft_new_page_shortcut();
            } else {
                send_new_slide_shortcut();
            }
        };
        if (!presentation_mode_active || app != presentation_mode_app) {
            create();
            return;
        }

        new_slide_in_progress = true;
        const bool has_annotatable_doc = presentation.has_document();
        const int initial_target = presentation.current_page() + 1;
        const int nav_steps = mint_ink::presentation_navigation_steps(app, initial_target);
        const auto mon = platform_session.current_monitor();
        int rx = 0;
        int ry = 0;
        int rw = mon.width;
        int rh = mon.height;
        if (has_annotatable_doc) {
            const auto& doc = presentation.document();
            rx = std::max(0, doc.win_x - mon.x);
            ry = std::max(0, doc.win_y - mon.y);
            rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
            rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
        }
        // Las miniaturas siguen siendo las del archivo anterior: durante la
        // transición no deben sobreescribir el índice que acabamos de fijar.
        visual_match_suspended_until_ms =
            mint_ink::TimerEngine::monotonic_now_ms() + 600 + 400 +
            (nav_steps > 0 ? 900 + nav_steps * 150 : 0) + 3000;

        send_shortcut("Escape", "Escape");
        run_later(600, [&, app, create, has_annotatable_doc, mon, rx, ry, rw, rh,
                        initial_target]() mutable {
            create();
            int target_page = initial_target;
            if (has_annotatable_doc) {
                target_page = presentation.insert_page_after_current(
                    canvas, mon.width, mon.height, rx, ry, rw, rh);
                toolbar.sync_presentation_status(
                    true, is_pptx_document(), current_document_name(),
                    presentation.current_page(), presentation.total_pages());
                redraw_canvas();
            }
            const int steps = mint_ink::presentation_navigation_steps(app, target_page);
            run_later(400, [&, app, steps]() {
                const char* shortcut = mint_ink::presentation_start_shortcut(app, true);
                send_shortcut(shortcut, shortcut);
                if (steps == 0) {
                    new_slide_in_progress = false;
                    visual_match_suspended_until_ms =
                        mint_ink::TimerEngine::monotonic_now_ms() + 1500;
                    toolbar.sync_presentation_mode(true);
                    return;
                }
                run_later(900, [&advance_presentation_slides, steps]() {
                    advance_presentation_slides(steps);
                });
            });
        });
    };

    ui_cbs.on_new_default = [&]() {
        if (focused_app() == mint_ink::FocusedApp::WORDCRAFT) {
            send_new_page_shortcut();
        } else {
            create_slide();
        }
    };
    ui_cbs.on_new_slide = [&]() {
        // WordCraft no tiene diapositivas: sólo funciona "Nueva página".
        if (focused_app() != mint_ink::FocusedApp::WORDCRAFT) {
            create_slide();
        }
    };
    ui_cbs.on_new_page = [&]() {
        if (focused_app() == mint_ink::FocusedApp::DECKCRAFT) {
            // En DeckCraft la página se crea con Ctrl+Shift+N desde el botón
            // principal; Ctrl+Enter no debe hacer nada.
            return;
        }
        send_new_page_shortcut();
    };
    ui_cbs.on_snapshot = [&]() {
        std::string en, em;
        const std::string saved = do_export_snapshot("", en, em);
        if (!saved.empty()) {
            std::string message = saved;
            if (last_snapshot_copied) {
                message += "\nCopiada al portapapeles.";
            }
            show_desktop_notification("Captura guardada", message.c_str(), "camera-photo");
        }
    };
    ui_cbs.on_save_presentation = [&]() {
        detect_and_sync_presentation(true);
        // Nunca exportar usando una sesión anterior si la ventana visible no
        // pudo vincularse inequívocamente a su archivo local.
        if (!detected_document_available || !detected_document_path_valid ||
            !presentation.has_document() ||
            presentation.document().file_path != detected_document_path) {
            show_desktop_notification(
                "No se pudo confirmar el archivo",
                "DeckCraft/el editor está visible, pero Mint Ink no pudo confirmar "
                "la ruta del PPTX activo. No se guardó para evitar modificar otro archivo.",
                "dialog-warning");
            return;
        }
        if (!presentation.has_document()) {
            show_desktop_notification("Sin documento", "No se detectó ningún PDF o PPTX en pantalla.", "dialog-warning");
            return;
        }
#ifndef _WIN32
        const bool deckcraft_save_target =
            detected_document_is_deckcraft ||
            focused_app() == mint_ink::FocusedApp::DECKCRAFT ||
            (presentation_mode_active &&
             presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT);
        if (deckcraft_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            int native_page = 0;
            int native_total = 0;
            std::vector<std::string> native_slide_ids;
            if (!mint_ink::DocumentDetector::get_deckcraft_selection(
                    presentation.document().file_path, &native_page, &native_total,
                    &native_slide_ids)) {
                show_desktop_notification(
                    "No se pudo identificar la diapositiva",
                    "DeckCraft no confirmó la selección actual. No se guardaron los trazos para evitar asignarlos a otra diapositiva.",
                    "dialog-warning");
                return;
            }
            const int previous_page = presentation.current_page();
            const auto mon = platform_session.current_monitor();
            const auto& doc = presentation.document();
            const int rx = std::max(0, doc.win_x - mon.x);
            const int ry = std::max(0, doc.win_y - mon.y);
            const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
            const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
            const bool presentation_changed = presentation.switch_page_from_host(
                native_page, native_slide_ids, canvas, mon.width, mon.height,
                rx, ry, rw, rh);
            if (presentation_changed || previous_page != native_page) redraw_canvas();
            presentation.sync_current_page(canvas, mon.width, mon.height,
                                           rx, ry, rw, rh);
        }
        // DeckCraft mantiene el documento en memoria. Antes de inyectar los
        // PNG de Mint Ink, persistimos esa versión para que el exportador lea
        // todas las diapositivas y no una copia anterior del PPTX en disco.
        if (deckcraft_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            std::string deckcraft_error;
            if (!mint_ink::DocumentDetector::save_deckcraft_active_pptx(
                    presentation.document().file_path, &deckcraft_error)) {
                show_desktop_notification(
                    "No se pudo guardar en DeckCraft",
                    deckcraft_error.c_str(),
                    "dialog-error");
                return;
            }
        }

        std::string onlyoffice_window_title = presentation.document().window_title;
        std::transform(onlyoffice_window_title.begin(), onlyoffice_window_title.end(),
                       onlyoffice_window_title.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        const bool onlyoffice_title_match =
            onlyoffice_window_title.find("onlyoffice") != std::string::npos ||
            onlyoffice_window_title.find("desktopeditors") != std::string::npos;
        const bool onlyoffice_save_target =
            focused_app() == mint_ink::FocusedApp::ONLYOFFICE ||
            onlyoffice_title_match ||
            (presentation_mode_active &&
             presentation_mode_app == mint_ink::FocusedApp::ONLYOFFICE);
        if (onlyoffice_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX &&
            page_matcher.page_count() == 0) {
            show_desktop_notification(
                "No se pudo identificar la diapositiva",
                "Mint Ink no pudo generar las miniaturas con el motor de ONLYOFFICE. "
                "No se guardaron los trazos para evitar asignarlos a una diapositiva incorrecta.",
                "dialog-error");
            return;
        }
        if (onlyoffice_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            std::string onlyoffice_path = presentation.document().file_path;
            const auto save_result = mint_ink::OnlyOfficeSaveAdapter::request_save_and_wait(
                onlyoffice_path,
                [&]() { send_shortcut("Control+S", "Control+s"); },
                presentation.total_pages());
            if (!save_result.success) {
                show_desktop_notification(
                    "No se confirmó el guardado de ONLYOFFICE",
                    save_result.message.c_str(),
                    "dialog-error");
                return;
            }
            if (!save_result.file_changed) {
                show_desktop_notification(
                    "ONLYOFFICE: archivo sin cambios detectables",
                    save_result.message.c_str(),
                    "dialog-information");
            }
        }
#endif
        const auto mon = platform_session.current_monitor();
        const auto& doc = presentation.document();
        const int rx = std::max(0, doc.win_x - mon.x);
        const int ry = std::max(0, doc.win_y - mon.y);
        const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
        const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
        presentation.sync_current_page(canvas, mon.width, mon.height, rx, ry, rw, rh);

        std::filesystem::path saved_path;
        std::string err;
        if (mint_ink::PresentationExporter::export_annotated(presentation, &saved_path, &err)) {
            show_desktop_notification("Presentación guardada", saved_path.string().c_str(), "document-save");
        } else {
            show_desktop_notification("Error al guardar", err.c_str(), "dialog-error");
        }
    };
    ui_cbs.on_adjust_page = [&](int delta) {
        if (!presentation.has_document()) return;
        const auto mon = platform_session.current_monitor();
        const auto& doc = presentation.document();
        const int rx = std::max(0, doc.win_x - mon.x);
        const int ry = std::max(0, doc.win_y - mon.y);
        const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
        const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
        presentation.switch_page(presentation.current_page() + delta, canvas,
                                 mon.width, mon.height, rx, ry, rw, rh);
        toolbar.sync_presentation_status(true, is_pptx_document(), doc.display_name,
                                         presentation.current_page(),
                                         presentation.total_pages());
        redraw_canvas();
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
    // DeckCraft no publica eventos de selección en esta integración; sondear
    // con una cadencia menor reduce el retraso al reordenar/eliminar diapositivas.
    g_timeout_add(250, +[](gpointer data) -> gboolean {
        auto* fn = static_cast<std::function<void()>*>(data);
        (*fn)();
        return G_SOURCE_CONTINUE;
    }, new std::function<void()>([&]() {
        if (!canvas.active_stroke().has_value()) {
            detect_and_sync_presentation(true);
        }
    }));

    int cx = 0, cy = 0;
    toolbar.center_position(cx, cy);
#ifdef _WIN32
    const auto monitors = mint_ink::query_win32_monitors();
#else
    Display* probe_dpy = XOpenDisplay(nullptr);
    const auto monitors = mint_ink::query_xrandr_monitors(probe_dpy);
    if (probe_dpy) XCloseDisplay(probe_dpy);
#endif
    const auto initial_mon = mint_ink::monitor_containing_point(monitors, cx, cy);

    std::string session_err;
    if (!platform_session.init(initial_mon, &session_err)) {
        GtkWidget* dlg = gtk_message_dialog_new(
            nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "%s", session_err.c_str());
        gtk_dialog_run(GTK_DIALOG(dlg));
        gtk_widget_destroy(dlg);
#ifndef _WIN32
        notify_uninit();
#endif
        return 1;
    }

    canvas.set_active_monitor_id(initial_mon.name);
#ifdef _WIN32
    if (!renderer.init(platform_session.canvas_window(), initial_mon.width, initial_mon.height)) {
        std::cerr << "Error inicializando CairoRenderer\n";
        return 1;
    }
#else
    if (!renderer.init(platform_session.display(), platform_session.canvas_window(),
                       platform_session.argb_visual(), initial_mon.width, initial_mon.height)) {
        std::cerr << "Error inicializando CairoRenderer\n";
        return 1;
    }
#endif

    if (!platform_session.compositor_active()) {
        renderer.set_static_snapshot(platform_session.capture_root_rect(initial_mon));
    }

    auto on_pointer_event = [&](const mint_ink::PointerInputEvent& ev) {
        if (ev.type == mint_ink::PointerEventType::DOWN) {
            const auto incoming_tool = canvas.active_tool();
            if ((incoming_tool == mint_ink::ToolType::PEN ||
                 incoming_tool == mint_ink::ToolType::HIGHLIGHTER ||
                 incoming_tool == mint_ink::ToolType::ERASER_STROKE) &&
                !sync_deckcraft_selection_before_ink()) {
                return;
            }

            // ONLYOFFICE no ofrece aquí una API pública de selección como
            // DeckCraft. Revalidamos visualmente la diapositiva justo antes
            // del primer punto de tinta, además del sondeo periódico.
            // Se identifica por el documento ya vinculado, sin alterar el
            // camino de selección nativa de DeckCraft.
            if (presentation.has_document() &&
                presentation.document().format == mint_ink::DocumentFormat::PPTX) {
                std::string title_lower = presentation.document().window_title;
                std::transform(title_lower.begin(), title_lower.end(),
                               title_lower.begin(), [](unsigned char ch) {
                                   return static_cast<char>(std::tolower(ch));
                               });
                if (title_lower.find("onlyoffice") != std::string::npos ||
                    title_lower.find("desktopeditors") != std::string::npos) {
                    detect_and_sync_presentation(true);
                }
            }
        }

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
            pending_damage.add(ev.x, ev.y, 24.0);
            schedule_redraw();
            ensure_laser_loop();
            return;
        }

        if (tool == mint_ink::ToolType::ERASER_STROKE) {
            if (ev.type == mint_ink::PointerEventType::DOWN) {
                pointer_is_down = true;
                last_eraser_x = ev.x;
                last_eraser_y = ev.y;
                if (canvas.erase_strokes_along_segment(ev.x, ev.y, ev.x, ev.y) > 0) {
                    pending_damage.add_box(canvas.last_erase_bounding_box(), 2.0);
                    schedule_redraw();
                }
            } else if (ev.type == mint_ink::PointerEventType::MOVE && pointer_is_down) {
                if (canvas.erase_strokes_along_segment(last_eraser_x, last_eraser_y, ev.x, ev.y) > 0) {
                    pending_damage.add_box(canvas.last_erase_bounding_box(), 2.0);
                    schedule_redraw();
                }
                last_eraser_x = ev.x;
                last_eraser_y = ev.y;
            } else if (ev.type == mint_ink::PointerEventType::UP) {
                pointer_is_down = false;
            }
            return;
        }

        if (tool == mint_ink::ToolType::PEN || tool == mint_ink::ToolType::HIGHLIGHTER) {
            const double radius =
                (tool == mint_ink::ToolType::HIGHLIGHTER ? canvas.highlighter_width()
                                                         : canvas.pen_width()) *
                    0.5 +
                12.0;
            if (ev.type == mint_ink::PointerEventType::DOWN) {
                pointer_is_down = true;
                last_pen_x = ev.x;
                last_pen_y = ev.y;
                canvas.begin_stroke(ev.x, ev.y, ev.pressure, ev.timestamp_ms);
                pending_damage.add(ev.x, ev.y, radius);
                schedule_redraw();
            } else if (ev.type == mint_ink::PointerEventType::MOVE && pointer_is_down) {
                if (canvas.append_stroke_point(ev.x, ev.y, ev.pressure, ev.timestamp_ms)) {
                    pending_damage.add(last_pen_x, last_pen_y, radius);
                    pending_damage.add(ev.x, ev.y, radius);
                    schedule_redraw();
                }
                last_pen_x = ev.x;
                last_pen_y = ev.y;
            } else if (ev.type == mint_ink::PointerEventType::UP && pointer_is_down) {
                pointer_is_down = false;
                canvas.end_stroke();
            }
        }
    };

    auto on_hotkey_action = [&](mint_ink::HotkeyAction act) {
        switch (act) {
            case mint_ink::HotkeyAction::TOGGLE_OVERLAY:
                canvas.set_tool(canvas.active_tool() == mint_ink::ToolType::PASSTHROUGH
                                    ? mint_ink::ToolType::PEN
                                    : mint_ink::ToolType::PASSTHROUGH);
                sync_overlay_interactivity();
                break;
            case mint_ink::HotkeyAction::TOOL_PASSTHROUGH:
                canvas.set_tool(mint_ink::ToolType::PASSTHROUGH);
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
    };

#ifdef _WIN32
    pointer_input.init(platform_session.canvas_window(), on_pointer_event);
    hotkeys.register_from_config(platform_session.canvas_window(), cfg.hotkeys, on_hotkey_action);
    ipc.attach_session_notifications(platform_session.canvas_window());

    platform_session.set_message_hook(
        [&](HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, LRESULT& res) -> bool {
            if (pointer_input.handle_message(hwnd, msg, wparam, lparam, res)) {
                return true;
            }
            if (msg == WM_HOTKEY && hotkeys.handle_hotkey_message(wparam)) {
                res = 0;
                return true;
            }
            if (ipc.handle_window_message(msg, wparam, lparam)) {
                res = 0;
                return true;
            }
            if (msg == WM_KEYDOWN) {
                if (wparam == VK_ESCAPE) {
                    canvas.set_tool(mint_ink::ToolType::PASSTHROUGH);
                    sync_overlay_interactivity();
                    res = 0;
                    return true;
                }
                if (wparam == 'E') {
                    canvas.clear_canvas();
                    redraw_canvas();
                    res = 0;
                    return true;
                }
            } else if (msg == WM_DISPLAYCHANGE) {
                toolbar.handle_screen_changed();
                relocate_overlay_to_toolbar_monitor();
                sync_overlay_interactivity();
            } else if (msg == WM_DWMCOMPOSITIONCHANGED) {
                const bool was_active = platform_session.compositor_active();
                platform_session.refresh_compositor_state();
                const bool now_active = platform_session.compositor_active();
                if (was_active && !now_active) {
                    renderer.set_static_snapshot(platform_session.capture_root_rect(platform_session.current_monitor()));
                } else if (!was_active && now_active) {
                    renderer.clear_static_snapshot();
                }
                redraw_canvas();
            }
            return false;
        });
#else
    pointer_input.init(platform_session.display(), platform_session.canvas_window(), on_pointer_event);
    hotkeys.register_from_config(platform_session.display(), cfg.hotkeys, on_hotkey_action);

    static GSourceFuncs x11_funcs = {x11_src_prepare, x11_src_check, x11_src_dispatch, nullptr, nullptr, nullptr};
    auto* x11_src = reinterpret_cast<X11GSource*>(g_source_new(&x11_funcs, sizeof(X11GSource)));
    x11_src->dpy = platform_session.display();
    x11_src->poll_fd.fd = ConnectionNumber(platform_session.display());
    x11_src->poll_fd.events = G_IO_IN;
    x11_src->poll_fd.revents = 0;
    x11_src->on_events = [&]() {
        while (XPending(platform_session.display()) > 0) {
            XEvent ev{};
            XNextEvent(platform_session.display(), &ev);
            if (pointer_input.handle_event(ev)) {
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
            } else if (ev.type == platform_session.xfixes_event_base() + XFixesSelectionNotify) {
                const bool was_active = platform_session.compositor_active();
                platform_session.refresh_compositor_state();
                const bool now_active = platform_session.compositor_active();
                if (was_active && !now_active) {
                    renderer.set_static_snapshot(platform_session.capture_root_rect(platform_session.current_monitor()));
                } else if (!was_active && now_active) {
                    renderer.clear_static_snapshot();
                }
                redraw_canvas();
            } else if (ev.type == platform_session.xrandr_event_base() + RRScreenChangeNotify) {
                XRRUpdateConfiguration(&ev);
                toolbar.handle_screen_changed();
                relocate_overlay_to_toolbar_monitor();
                sync_overlay_interactivity();
            }
        }
    };
    g_source_add_poll(reinterpret_cast<GSource*>(x11_src), &x11_src->poll_fd);
    g_source_attach(reinterpret_cast<GSource*>(x11_src), nullptr);
#endif

#ifndef _WIN32
    mint_ink::OnlyOfficePluginBridge onlyoffice_plugin_bridge;
    if (onlyoffice_plugin_bridge.start([&](int slide_index_zero_based,
                                                        const std::vector<std::string>& slide_ids) {
            auto* task = new std::function<void()>([&, slide_index_zero_based, slide_ids]() {
                const int target_page = slide_index_zero_based + 1;
                std::cerr << "Mint Ink: evento del plugin ONLYOFFICE recibido; índice="
                          << slide_index_zero_based << ", diapositiva=" << target_page
                          << ", secuencia=" << slide_ids.size() << "\n";
                if (!presentation.has_document()) {
                    std::cerr << "Mint Ink: evento ignorado: no hay un documento de presentación "
                                 "vinculado en PresentationSession.\n";
                    return;
                }
                if (presentation.document().format != mint_ink::DocumentFormat::PPTX) {
                    std::cerr << "Mint Ink: evento ignorado: el documento vinculado no es PPTX; ruta="
                              << presentation.document().file_path << "\n";
                    return;
                }
                const int previous_page = presentation.current_page();
                const auto mon = platform_session.current_monitor();
                const auto& doc = presentation.document();
                const int rx = std::max(0, doc.win_x - mon.x);
                const int ry = std::max(0, doc.win_y - mon.y);
                const int rw = doc.win_w > 0 ? std::min(doc.win_w, mon.width - rx) : mon.width;
                const int rh = doc.win_h > 0 ? std::min(doc.win_h, mon.height - ry) : mon.height;
                onlyoffice_plugin_event_received = true;
                const bool remapped = presentation.switch_page_from_host(
                    target_page, slide_ids, canvas, mon.width, mon.height, rx, ry, rw, rh);
                toolbar.sync_presentation_status(true, true, doc.display_name,
                    presentation.current_page(), presentation.total_pages());
                if (remapped || presentation.current_page() != previous_page) {
                    std::cerr << "Mint Ink: secuencia ONLYOFFICE sincronizada; página "
                              << previous_page << " -> " << presentation.current_page()
                              << ", diapositivas=" << presentation.total_pages()
                              << ", páginas anotadas=" << presentation.pages().size() << "\n";
                    redraw_canvas();
                } else {
                    std::cerr << "Mint Ink: secuencia recibida; página activa="
                              << presentation.current_page() << ", diapositivas="
                              << presentation.total_pages() << "\n";
                }
            });
            g_idle_add(+[](gpointer data) -> gboolean {
                std::unique_ptr<std::function<void()>> callback(
                    static_cast<std::function<void()>*>(data));
                (*callback)();
                return G_SOURCE_REMOVE;
            }, task);
        })) {
        std::cerr << "Mint Ink: puente del plugin ONLYOFFICE escuchando en 127.0.0.1:17643\n";
    } else {
        std::cerr << "Mint Ink: no se pudo iniciar el puente del plugin ONLYOFFICE; "
                     "se conservará el match visual como alternativa.\n";
    }
#endif

    sync_timer_ui();
    sync_overlay_interactivity();
    platform_session.raise_external_window(toolbar.native_window_id());

    gtk_main();

#ifndef _WIN32
    g_source_destroy(reinterpret_cast<GSource*>(x11_src));
    g_source_unref(reinterpret_cast<GSource*>(x11_src));
#endif
    ipc.shutdown();
    renderer.shutdown();
    platform_session.shutdown();
#ifndef _WIN32
    notify_uninit();
#endif
    return 0;
}