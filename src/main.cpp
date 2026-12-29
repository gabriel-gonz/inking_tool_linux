#include "core/canvas_state.hpp"
#include "core/config_manager.hpp"
#include "core/path_sanitizer.hpp"
#include "core/presentation_session.hpp"
#include "core/presentation_host.hpp"
#include "core/document_fingerprint.hpp"
#include "core/presence_tracker.hpp"
#include "core/presentation_viewport.hpp"
#include "core/timer_engine.hpp"
#include "core/utf8_paths.hpp"
#include "core/visual_page_matcher.hpp"
#include "export/presentation_exporter.hpp"
#include "export/thumbnail_loader.hpp"
#include "graphics/cairo_renderer.hpp"
#include "platform/document_detector.hpp"
#ifndef _WIN32
#include "platform/deckcraft/deckcraft_adapter.hpp"
#endif
#ifndef _WIN32
#include "platform/onlyoffice/onlyoffice_adapter.hpp"
#include "core/ink_layer_plan.hpp"
#include "export/ink_layer_files.hpp"
#endif
#include "platform/user_dirs.hpp"
#include "ui/clipboard.hpp"
#include "ui/floating_toolbar.hpp"
#include "ui/save_prompt.hpp"
#include "ui/timer_display.hpp"

#include <gtk/gtk.h>

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#include "platform/win32/win32_powerpoint_exporter.hpp"
#include "ipc/win32_ipc_controller.hpp"
#include "platform/win32/global_hotkeys.hpp"
#include "platform/win32/win32_input.hpp"
#include "platform/win32/win32_monitor.hpp"
#include "platform/win32/win32_session.hpp"
#include <gdk/gdkwin32.h>
#include <objbase.h>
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
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <system_error>
#include <thread>
#include <utility>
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

// Muestra «Guardando…» mientras exista. `busy` pausa el dibujo y la detección,
// igual que mientras se muestra un aviso.
class SavingScope {
public:
    SavingScope(mint_ink::FloatingToolbar& toolbar, bool& busy)
        : toolbar_(toolbar), busy_(busy), was_busy_(std::exchange(busy, true)) {
        toolbar_.set_save_in_progress(true);
        while (gtk_events_pending()) gtk_main_iteration();
    }
    ~SavingScope() {
        toolbar_.set_save_in_progress(false);
        busy_ = was_busy_;
    }
    SavingScope(const SavingScope&) = delete;
    SavingScope& operator=(const SavingScope&) = delete;

private:
    mint_ink::FloatingToolbar& toolbar_;
    bool& busy_;
    bool was_busy_;
};

// Ejecuta un trabajo que bloquea sin detener la interfaz, para que «Guardando…»
// llegue a pintarse. `work` no debe usar GTK ni X11. En Windows se ejecuta
// directamente.
bool run_without_blocking_ui(const std::function<bool()>& work) {
#ifdef _WIN32
    return work();
#else
    auto task = std::async(std::launch::async, work);
    while (task.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready) {
        while (gtk_events_pending()) gtk_main_iteration();
    }
    return task.get();
#endif
}

#ifdef _WIN32
// Lo que se consulta a Windows y a PowerPoint en cada sondeo. Puede tardar
// (PowerPoint responde despacio mientras proyecta), así que no toca GTK ni el
// estado de la aplicación y puede ejecutarse en otro hilo.
struct HostSnapshot {
    std::optional<mint_ink::DetectedDocument> detected;
    std::string diagnostic;
    std::optional<mint_ink::PowerPointSlideSelection> selection;
    std::string selection_error;
};

HostSnapshot take_host_snapshot(HWND canvas, HWND toolbar, bool allow_cached_sequence) {
    HostSnapshot snapshot;
    snapshot.detected = mint_ink::DocumentDetector::detect_visible_document(
        canvas, toolbar, &snapshot.diagnostic);
    const auto& doc = snapshot.detected;
    if (doc && doc->valid() &&
        (doc->format == mint_ink::DocumentFormat::PPTX ||
         doc->format == mint_ink::DocumentFormat::PPTM) &&
        mint_ink::identify_presentation_host(doc->window_title, doc->window_class) ==
            mint_ink::FocusedApp::POWERPOINT) {
        mint_ink::PowerPointSlideSelection selection;
        if (mint_ink::query_open_powerpoint_slide_selection(
                mint_ink::path_from_utf8(doc->file_path), doc->native_window_id,
                selection, &snapshot.selection_error, allow_cached_sequence)) {
            snapshot.selection = std::move(selection);
        }
    }
    return snapshot;
}
#endif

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
#ifdef _WIN32
    bool powerpoint_selection_confirmed = false;
    // Invalida los sondeos en curso cuando se consulta PowerPoint directamente.
    unsigned host_sync_generation = 0;
#endif
    std::string detected_document_path;
    mint_ink::DocumentFormat detected_document_format = mint_ink::DocumentFormat::UNKNOWN;
    std::string detected_document_name;
    bool presentation_mode_active = false;
    mint_ink::FocusedApp presentation_mode_app = mint_ink::FocusedApp::OTHER;
    bool new_slide_in_progress = false;
    gint64 visual_match_suspended_until_ms = 0;
    // Aviso de guardado: cierre del documento y salida de la proyección.
    bool save_prompt_open = false;
    bool close_prompt_pending = false;
    // Guardado pedido durante una proyección que no admite ediciones.
    bool save_when_slideshow_ends = false;
    std::map<std::string, mint_ink::PresenceTracker> document_presence;
    mint_ink::PresenceTracker slideshow_presence{2};
    // Cambios de proyección provocados por la barra: ya tienen su propio aviso.
    gint64 slideshow_entry_expected_until_ms = 0;
    gint64 slideshow_exit_expected_until_ms = 0;
    constexpr gint64 kSlideshowEntryGraceMs = 8000;
    constexpr gint64 kSlideshowExitGraceMs = 3000;
    std::set<std::string> locked_documents;
    std::set<std::string> pending_notified;
#ifndef _WIN32
    bool onlyoffice_plugin_event_received = false;
    // El complemento informa la proyección; no hace falta comparar capturas.
    bool onlyoffice_show_event_received = false;
    mint_ink::OnlyOfficeAdapter onlyoffice_adapter;
    // Dónde está la diapositiva en pantalla, según el editor.
    std::optional<mint_ink::SlideRect> host_slide_rect;
    double host_slide_aspect = 0.0;
    gint64 host_slide_rect_ms = 0;
    bool deckcraft_presenting = false;
    mint_ink::StrokeSlideRects stroke_slide_rects;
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

    auto refresh_compositor_state_and_redraw = [&]() {
        const bool was_active = platform_session.compositor_active();
        platform_session.refresh_compositor_state();
        const bool now_active = platform_session.compositor_active();
        if (was_active && !now_active) {
            renderer.set_static_snapshot(platform_session.capture_root_rect(platform_session.current_monitor()));
        } else if (!was_active && now_active) {
            renderer.clear_static_snapshot();
        }
        redraw_canvas();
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

    // Resaltador de cursor: el lienzo no captura el ratón, así que la posición
    // del puntero se consulta periódicamente mientras la herramienta está activa.
    guint cursor_halo_source_id = 0;
    int cursor_halo_ticks = 0;
    bool cursor_halo_hidden = false;  // durante una captura

    auto update_cursor_halo = [&]() {
        std::optional<mint_ink::CursorPosition> next;
        int root_x = 0;
        int root_y = 0;
        if (!cursor_halo_hidden && platform_session.query_pointer(root_x, root_y)) {
            const auto mon = platform_session.current_monitor();
            const int x = root_x - mon.x;
            const int y = root_y - mon.y;
            if (x >= 0 && y >= 0 && x < mon.width && y < mon.height) {
                next = mint_ink::CursorPosition{static_cast<double>(x), static_cast<double>(y)};
            }
        }
        const auto previous = canvas.cursor_position();
        if (!canvas.set_cursor_position(next)) return;
        constexpr double kMargin = mint_ink::kCursorHaloRadiusPx + 2.0;
        if (previous) pending_damage.add(previous->x, previous->y, kMargin);
        if (next) pending_damage.add(next->x, next->y, kMargin);
        schedule_redraw();
    };

    auto sync_cursor_halo = [&]() {
        if (canvas.active_tool() != mint_ink::ToolType::CURSOR_HIGHLIGHT) return;
        update_cursor_halo();
        if (cursor_halo_source_id != 0) return;
        cursor_halo_source_id = g_timeout_add_full(
            G_PRIORITY_DEFAULT, 16,
            +[](gpointer data) -> gboolean {
                return (*static_cast<std::function<gboolean()>*>(data))();
            },
            new std::function<gboolean()>([&]() -> gboolean {
                if (canvas.active_tool() != mint_ink::ToolType::CURSOR_HIGHLIGHT) {
                    cursor_halo_source_id = 0;
                    return G_SOURCE_REMOVE;
                }
                update_cursor_halo();
                // Una proyección u otra ventana puede taparlo. Solo se eleva si
                // deja pasar los clics: con pizarra taparía la barra.
                if (++cursor_halo_ticks >= 30) {
                    cursor_halo_ticks = 0;
                    if (!save_prompt_open && !canvas.is_overlay_interactive()) {
                        platform_session.raise_window();
                    }
                }
                return G_SOURCE_CONTINUE;
            }),
            +[](gpointer data) {
                delete static_cast<std::function<gboolean()>*>(data);
            });
    };

    auto sync_toolbar_tool_state = [&]() {
        toolbar.sync_tool_state(canvas.active_tool(), canvas.backdrop_mode(), canvas.selected_color());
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
        sync_toolbar_tool_state();
        sync_cursor_halo();
        redraw_canvas();
    };

    auto set_tool_and_sync_overlay = [&](mint_ink::ToolType tool) {
        canvas.set_tool(tool);
        sync_overlay_interactivity();
    };

    auto set_backdrop_and_sync_overlay = [&](mint_ink::BackdropMode backdrop) {
        canvas.set_backdrop(backdrop);
        sync_overlay_interactivity();
    };

    auto clear_canvas_and_redraw = [&]() {
        const bool changed = canvas.clear_canvas();
        redraw_canvas();
        return changed;
    };

    auto undo_and_redraw = [&]() {
        const bool changed = canvas.undo();
        redraw_canvas();
        return changed;
    };

    auto redo_and_redraw = [&]() {
        const bool changed = canvas.redo();
        redraw_canvas();
        return changed;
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

    auto save_config_and_sync_overlay_ui = [&]() {
        (void)config_mgr.save(cfg);
        sync_overlay_interactivity();
        sync_timer_ui();
    };

    auto persist_timer_configuration_and_sync_ui = [&](mint_ink::TimerMode mode,
                                                       uint32_t seconds) {
        cfg.timer.default_mode = mode;
        if (mode == mint_ink::TimerMode::COUNTDOWN) {
            cfg.timer.default_countdown_sec = seconds;
        }
        (void)config_mgr.save(cfg);
        sync_timer_ui();
    };

    auto reset_timer_and_sync_ui = [&]() {
        timer.reset();
        sync_timer_ui();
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

    auto toggle_timer_and_sync_ui = [&]() {
        timer.toggle_start_pause();
        sync_timer_ui();
        ensure_timer_loop();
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
                const double sx =
                    static_cast<double>(target.width) / static_cast<double>(prev.width);
                const double sy =
                    static_cast<double>(target.height) / static_cast<double>(prev.height);
                canvas.scale_strokes(sx, sy);
#ifndef _WIN32
                for (const auto& stroke : canvas.strokes()) {
                    const auto it = stroke_slide_rects.find(stroke.id);
                    if (it == stroke_slide_rects.end()) continue;
                    auto& rect = it->second;
                    rect = {rect.x * sx, rect.y * sy, rect.width * sx, rect.height * sy};
                }
#endif
            }
            canvas.set_active_monitor_id(target.name);
            platform_session.reposition(target);
            renderer.resize(target.width, target.height);
            redraw_canvas();
        }
    };

    auto handle_display_configuration_changed = [&]() {
        toolbar.handle_screen_changed();
        relocate_overlay_to_toolbar_monitor();
        sync_overlay_interactivity();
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

        std::error_code ec;        std::filesystem::create_directories(sanitized.resolved_path.parent_path(), ec);

        toolbar.hide_for_snapshot(true);
        timer_hud.hide();
        // El halo está en pantalla: se retira para que no salga en la captura.
        cursor_halo_hidden = true;
        if (canvas.set_cursor_position(std::nullopt)) redraw_canvas();
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(35000);

        const auto mon = platform_session.current_monitor();
        cairo_surface_t* desktop = platform_session.capture_root_rect(mon);
        toolbar.hide_for_snapshot(false);
        cursor_halo_hidden = false;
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
        set_tool_and_sync_overlay(t);
        return true;
    };
    ipc_handlers.set_backdrop = [&](mint_ink::BackdropMode b) {
        set_backdrop_and_sync_overlay(b);
        return true;
    };
    ipc_handlers.set_color = [&](const std::string& hex) {
        if (!canvas.set_color(hex)) return false;
        sync_toolbar_tool_state();
        return true;
    };
    ipc_handlers.clear_canvas = [&]() {
        return clear_canvas_and_redraw();
    };
    ipc_handlers.undo = [&]() {
        return undo_and_redraw();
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
        reset_timer_and_sync_ui();
        return true;
    };
    ipc_handlers.timer_configure = [&](mint_ink::TimerMode m, uint32_t sec) {
        if (!timer.configure(m, sec)) return false;
        persist_timer_configuration_and_sync_ui(m, sec);
        toolbar.set_timer_config_values(m, sec);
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
        set_tool_and_sync_overlay(mint_ink::ToolType::PASSTHROUGH);
        hotkeys.ungrab_all();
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
        set_tool_and_sync_overlay(t);
    };
    ui_cbs.on_backdrop_toggled = [&](mint_ink::BackdropMode b) {
        set_backdrop_and_sync_overlay(b);
    };
    ui_cbs.on_color_selected = [&](const std::string& hex) {
        canvas.set_color(hex);
        sync_toolbar_tool_state();
    };
    ui_cbs.on_undo = [&]() {
        (void)undo_and_redraw();
    };
    ui_cbs.on_redo = [&]() {
        (void)redo_and_redraw();
    };
    ui_cbs.on_clear = [&]() {
        (void)clear_canvas_and_redraw();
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

    auto sync_presentation_status = [&](bool has_document, bool is_pptx,
                                        const std::string& document_name) {
        const auto format = detected_document_available
            ? detected_document_format
            : (presentation.has_document() ? presentation.document().format
                                           : mint_ink::DocumentFormat::UNKNOWN);
        toolbar.set_save_blocked(!mint_ink::can_save_annotations(format));
        toolbar.sync_presentation_status(
            has_document, is_pptx, document_name,
            presentation.current_page(), presentation.total_pages());
    };

    auto make_document_viewport = [](const auto& document, const auto& monitor) {
        return mint_ink::make_presentation_viewport(
            document.win_x, document.win_y, document.win_w, document.win_h,
            monitor.x, monitor.y, monitor.width, monitor.height);
    };

    auto sync_current_presentation_page = [&]() {
        if (!presentation.has_document()) return;
        const auto monitor = platform_session.current_monitor();
        const auto& document = presentation.document();
        const auto viewport = make_document_viewport(document, monitor);
        presentation.sync_current_page(
            canvas, monitor.width, monitor.height,
            viewport.x, viewport.y, viewport.width, viewport.height);
    };

    auto apply_host_slide_selection = [&](int page_number,
                                          const std::vector<std::string>& slide_ids,
                                          const auto& monitor,
                                          const auto& viewport) {
        const int previous_page = presentation.current_page();
        const bool presentation_changed = presentation.switch_page_from_host(
            page_number, slide_ids, canvas,
            monitor.width, monitor.height,
            viewport.x, viewport.y, viewport.width, viewport.height);
        if (presentation_changed || page_number != previous_page) {
            redraw_canvas();
        }
    };

#ifndef _WIN32
    auto apply_deckcraft_selection = [&](const mint_ink::DeckCraftSlideSelection& selection,
                                         const auto& monitor,
                                         const auto& viewport) {
        host_slide_rect.reset();
        host_slide_aspect = selection.slide_aspect;
        host_slide_rect_ms = mint_ink::TimerEngine::monotonic_now_ms();
        deckcraft_presenting = selection.presenting;
        if (selection.slide_in_window) {
            const auto& doc = presentation.document();
            const auto& rect = *selection.slide_in_window;
            host_slide_rect = mint_ink::SlideRect{
                doc.win_x - monitor.x + rect.x * doc.win_w,
                doc.win_y - monitor.y + rect.y * doc.win_h,
                rect.width * doc.win_w, rect.height * doc.win_h};
        }
        apply_host_slide_selection(
            selection.page_number, selection.slide_ids, monitor, viewport);
    };

    // Rectángulo de la diapositiva visible en coordenadas de los trazos.
    auto current_slide_rect = [&]() -> std::optional<mint_ink::SlideRect> {
        // Los editores lo repiten al menos cada segundo; uno viejo no sirve.
        constexpr gint64 kMaxAgeMs = 3000;
        if (mint_ink::TimerEngine::monotonic_now_ms() - host_slide_rect_ms > kMaxAgeMs) {
            return std::nullopt;
        }
        if (host_slide_aspect > 0.0 &&
            (deckcraft_presenting ||
             mint_ink::DocumentDetector::is_slideshow_visible(platform_session.display()))) {
            const auto mon = platform_session.current_monitor();
            return mint_ink::fit_slide_rect({0, 0, mon.width, mon.height}, host_slide_aspect);
        }
        return host_slide_rect;
    };
#endif
    auto reset_presentation_mode = [&]() {
        if (!presentation_mode_active || new_slide_in_progress) return;
        presentation_mode_active = false;
        presentation_mode_app = mint_ink::FocusedApp::OTHER;
        toolbar.sync_presentation_mode(false);
    };
    auto run_later = [](guint ms, std::function<void()> task) {
        g_timeout_add(ms, +[](gpointer data) -> gboolean {
            auto* fn = static_cast<std::function<void()>*>(data);
            (*fn)();
            delete fn;
            return G_SOURCE_REMOVE;
        }, new std::function<void()>(std::move(task)));
    };

    auto ask_save = [&](mint_ink::SavePromptReason reason, const std::string& name) {
        (void)canvas.end_stroke();
        pointer_is_down = false;
        const auto mon = platform_session.current_monitor();
        save_prompt_open = true;
        const auto choice = mint_ink::show_save_prompt(
            reason, name, GdkRectangle{mon.x, mon.y, mon.width, mon.height});
        save_prompt_open = false;
        return choice;
    };

    auto presence_of = [&](const std::string& path) -> mint_ink::PresenceTracker& {
        return document_presence.try_emplace(path, 3).first->second;
    };

    auto note_document_open = [&](const std::string& path) {
        std::error_code ec;
        if (std::filesystem::exists(
                mint_ink::office_lock_path(mint_ink::path_from_utf8(path)), ec)) {
            locked_documents.insert(path);
        }
        (void)presence_of(path).update(true);
    };

    auto is_document_open = [&](const mint_ink::DetectedDocument& doc) -> bool {
        std::error_code ec;
        if (locked_documents.count(doc.file_path) != 0 &&
            !std::filesystem::exists(
                mint_ink::office_lock_path(mint_ink::path_from_utf8(doc.file_path)), ec) &&
            !ec) {
            return false;
        }
#ifdef _WIN32
        return mint_ink::DocumentDetector::is_window_open(doc.native_window_id);
#else
        if (mint_ink::identify_presentation_host(doc.window_title, {}) ==
            mint_ink::FocusedApp::DECKCRAFT) {
            const auto listed = mint_ink::DeckCraftAdapter::is_document_open(doc.file_path);
            if (listed.has_value()) return *listed;
        }
        return mint_ink::DocumentDetector::is_window_open(
            platform_session.display(), doc.native_window_id);
#endif
    };

    // Guarda una sesión sin depender de que sea la que está en pantalla.
    auto save_session_to_file = [&](const mint_ink::PresentationSession& session) -> bool {
        std::filesystem::path saved_path = session.annotated_output_path();
        std::string error;
        bool ok = false;
        {
            const SavingScope progress(toolbar, save_prompt_open);
#ifdef _WIN32
            // PowerPoint bloquea el archivo mientras está abierto: se usa COM.
            if (mint_ink::identify_presentation_host(
                    session.document().window_title, session.document().window_class) ==
                    mint_ink::FocusedApp::POWERPOINT &&
                is_document_open(session.document())) {
                ok = mint_ink::save_open_powerpoint_annotations(session, &error);
            } else
#endif
            ok = run_without_blocking_ui([&]() {
                return mint_ink::PresentationExporter::export_annotated(
                    session, &saved_path, &error);
            });
        }
        if (!ok) {
            show_desktop_notification("Error al guardar", error.c_str(), "dialog-error");
            return false;
        }
        show_desktop_notification("Presentación guardada", saved_path.string().c_str(), "document-save");
        return true;
    };

    auto prompt_document_closed = [&](const std::string& path) {
        const bool is_current =
            presentation.has_document() && presentation.document().file_path == path;
        const auto parked = presentation.pending_session(path);
        if (!is_current && !parked) {
            close_prompt_pending = false;
            return;
        }
        if (is_current) sync_current_presentation_page();
        const mint_ink::PresentationSession& target = is_current ? presentation : *parked;
        const std::string name = target.document().display_name;

        auto choice = ask_save(mint_ink::SavePromptReason::DOCUMENT_CLOSED, name);
        // Si el guardado falla se vuelve a preguntar, para no perder la tinta.
        while (choice == mint_ink::SavePromptChoice::SAVE && !save_session_to_file(target)) {
            choice = ask_save(mint_ink::SavePromptReason::DOCUMENT_CLOSED, name);
        }
        if (choice != mint_ink::SavePromptChoice::CANCEL) {
            if (is_current) {
                presentation.clear_document();
                canvas.replace_strokes({});
                page_matcher.clear();
                reset_presentation_mode();
                toolbar.sync_presentation_status(false, false, "", 1, 0);
                redraw_canvas();
            } else {
                presentation.discard_pending(path);
            }
            document_presence.erase(path);
            locked_documents.erase(path);
            pending_notified.erase(path);
        }
        close_prompt_pending = false;
    };

    auto schedule_close_prompt = [&](const std::string& path) {
        close_prompt_pending = true;
        run_later(0, [&prompt_document_closed, path]() { prompt_document_closed(path); });
    };

    // Devuelve true mientras no se deba sustituir la sesión actual porque su
    // documento se está cerrando con trazos pendientes.
    auto check_document_closed =
        [&](const std::optional<mint_ink::DetectedDocument>& detected) -> bool {
        if (close_prompt_pending) return true;
        if (!presentation.has_document()) return false;
        const std::string path = presentation.document().file_path;
        if (detected && detected->file_path == path) {
            note_document_open(path);
            return false;
        }
        const bool unsaved = presentation.has_unsaved_annotations(canvas);
        auto& presence = presence_of(path);
        if (presence.update(is_document_open(presentation.document())) ==
            mint_ink::PresenceChange::DISAPPEARED) {
            if (!unsaved) return false;
            schedule_close_prompt(path);
            return true;
        }
        return unsaved && presence.disappearing();
    };

    // Presentaciones apartadas con trazos pendientes: avisar si se cierran.
    auto watch_pending_documents = [&]() {
        if (close_prompt_pending) return;
        for (const auto& path : presentation.pending_documents()) {
            const auto parked = presentation.pending_session(path);
            if (presence_of(path).update(is_document_open(parked->document())) ==
                mint_ink::PresenceChange::DISAPPEARED) {
                schedule_close_prompt(path);
                return;
            }
        }
    };

#ifdef _WIN32
    auto apply_host_snapshot = [&](bool run_visual_match, const HostSnapshot& snapshot) {
        if (save_prompt_open) return;
        const auto& detected = snapshot.detected;
        const auto& detection_diagnostic = snapshot.diagnostic;
#else
    auto detect_and_sync_presentation = [&](bool run_visual_match) {
        if (save_prompt_open) return;
        auto detected = mint_ink::DocumentDetector::detect_visible_document(
            platform_session.display(), platform_session.canvas_window(), toolbar.native_window_id());
#endif
        if (check_document_closed(detected)) return;
        if (!detected.has_value()) {
#ifdef _WIN32
            std::cerr << "Mint Ink: [DETECT] no se encontró un documento visible confirmado.";
            if (!detection_diagnostic.empty()) {
                std::cerr << detection_diagnostic;
            } else {
                std::cerr << " No hubo ventanas candidatas con título legible.";
            }
            std::cerr << "\n";
#endif
            detected_document_available = false;
            detected_document_path_valid = false;
            detected_document_is_deckcraft = false;
#ifdef _WIN32
            powerpoint_selection_confirmed = false;
#endif
            detected_document_path.clear();
            detected_document_format = mint_ink::DocumentFormat::UNKNOWN;
            detected_document_name.clear();
            if (!presentation.has_document()) {
                reset_presentation_mode();
            }
            sync_presentation_status(
                presentation.has_document(), is_pptx_document(), current_document_name());
            return;
        }

        detected_document_available = true;
        detected_document_path_valid = detected->valid();
#ifndef _WIN32
        detected_document_is_deckcraft =
            mint_ink::identify_presentation_host(detected->window_title, {}) ==
                mint_ink::FocusedApp::DECKCRAFT ||
            mint_ink::GlobalHotkeys::detect_focused_app(platform_session.display()) ==
                mint_ink::FocusedApp::DECKCRAFT ||
            presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT;
#else
        detected_document_is_deckcraft = false;
#endif
        detected_document_path = detected->file_path;
        detected_document_format = detected->format;
        detected_document_name = detected->display_name;
#ifdef _WIN32
        const bool is_powerpoint =
            mint_ink::identify_presentation_host(detected->window_title, detected->window_class) ==
            mint_ink::FocusedApp::POWERPOINT;
#else
        const bool is_powerpoint = false;
#endif
        if (!detected_document_path_valid) {
            std::cerr << "Mint Ink Toolbar: Deck/editor detectado pero no se pudo confirmar "
                         "la ruta del PPTX/PDF activo; se bloqueará el guardado para evitar "
                         "exportar en una presentación anterior. Título: "
                      << detected->window_title << "\\n";
        }

        const auto mon = platform_session.current_monitor();
        const auto viewport = make_document_viewport(*detected, mon);
        const int rx = viewport.x;
        const int ry = viewport.y;
        const int rw = viewport.width;
        const int rh = viewport.height;

        const std::string previous_path =
            presentation.has_document() ? presentation.document().file_path : std::string{};
        const bool is_new_doc = presentation.set_document(
            *detected, canvas, mon.width, mon.height, rx, ry, rw, rh);
#ifndef _WIN32
        // Plugin events belong to a specific open document. Do not let an
        // event from a previous deck permanently disable visual fallback.
        if (is_new_doc) {
            onlyoffice_plugin_event_received = false;
            onlyoffice_show_event_received = false;
            host_slide_rect.reset();
            host_slide_aspect = 0.0;
            deckcraft_presenting = false;
        }
#endif

        // Keep the visual page indexer synchronized for hosts that rely on
        // thumbnail matching when the same document is rewritten or reopened.
        static mint_ink::DocumentFingerprint indexed_document_fingerprint;
        bool document_content_changed = false;
        if (detected->valid()) {
            std::error_code fingerprint_ec;
            const auto file_size = std::filesystem::file_size(
                detected->file_path, fingerprint_ec);
            const auto file_mtime = fingerprint_ec
                ? std::filesystem::file_time_type{}
                : std::filesystem::last_write_time(detected->file_path, fingerprint_ec);
            if (!fingerprint_ec) {
                document_content_changed = indexed_document_fingerprint.observe(
                    detected->file_path, file_size, file_mtime);
            }
        }

        if (is_new_doc) {
            save_when_slideshow_ends = false;
            reset_presentation_mode();
            note_document_open(presentation.document().file_path);
            const auto parked = presentation.pending_session(previous_path);
            if (parked && mint_ink::can_save_annotations(parked->document().format) &&
                pending_notified.insert(previous_path).second) {
                const std::string message = parked->document().display_name +
                    ": se conservan y se te preguntará al cerrarla o al salir de Mint Ink.";
                show_desktop_notification(
                    "Trazos pendientes de guardar", message.c_str(), "dialog-information");
            }
            redraw_canvas();
        }
        if (is_new_doc || document_content_changed) {
            if (is_powerpoint) {
                // PowerPoint entrega la secuencia e identidad mediante COM.
                // No necesitamos generar miniaturas ni comparar capturas.
                page_matcher.clear();
            } else {
                std::vector<mint_ink::GrayThumbnail> thumbs;
                std::string thumbnail_error;
                if (mint_ink::ThumbnailLoader::load_thumbnails(
                        *detected, thumbs, &thumbnail_error) && !thumbs.empty()) {
                    page_matcher.set_thumbnails(std::move(thumbs));
                    presentation.reconcile_total_pages(page_matcher.page_count(), canvas);
                    redraw_canvas();
                    std::cerr << "Mint Ink: secuencia de diapositivas actualizada: "
                              << page_matcher.page_count() << " páginas en "
                              << detected->display_name << "\\n";
                } else if (is_new_doc) {
                    page_matcher.clear();
                    std::cerr << "Mint Ink: no se pudieron cargar miniaturas: "
                              << thumbnail_error << "\\n";
                } else {
                    page_matcher.clear();
                    std::cerr << "Mint Ink: no se pudo refrescar la secuencia del documento modificado: "
                              << thumbnail_error << "\\n";
                }
            }
        }

#ifdef _WIN32
        powerpoint_selection_confirmed = false;
        if (is_powerpoint && detected_document_path_valid &&
            (presentation.document().format == mint_ink::DocumentFormat::PPTX ||
             presentation.document().format == mint_ink::DocumentFormat::PPTM)) {
            static std::string last_powerpoint_selection_signature;
            static std::string last_powerpoint_selection_error;
            const std::string& selection_error = snapshot.selection_error;
            if (snapshot.selection) {
                const auto& native_selection = *snapshot.selection;
                std::string signature =
                    std::to_string(native_selection.window_id) + ":" +
                    std::to_string(native_selection.page_number);
                for (const auto& id : native_selection.slide_ids) {
                    signature += ":" + id;
                }
                if (signature != last_powerpoint_selection_signature) {
                    std::cerr << "Mint Ink: PowerPoint COM confirmó diapositiva "
                              << native_selection.page_number << " de "
                              << native_selection.slide_ids.size() << "; SlideID="
                              << native_selection.slide_ids[static_cast<std::size_t>(
                                     native_selection.page_number - 1)] << "\\n";
                    last_powerpoint_selection_signature = std::move(signature);
                }
                last_powerpoint_selection_error.clear();
                apply_host_slide_selection(
                    native_selection.page_number, native_selection.slide_ids, mon, viewport);
                powerpoint_selection_confirmed = true;
            } else {
                if (selection_error != last_powerpoint_selection_error) {
                    std::cerr << "Mint Ink: PowerPoint no confirmó la diapositiva activa; "
                              << "no se usará el match visual: " << selection_error << "\\n";
                    last_powerpoint_selection_error = selection_error;
                }
            }
        }
#endif

#ifndef _WIN32
        // DeckCraft proporciona la selección exacta mediante su API nativa.
        // No usar comparación visual en esta aplicación: una miniatura ausente
        // o una transición de renderizado puede devolver una diapositiva errónea.
        const bool is_deckcraft =
            mint_ink::identify_presentation_host(detected->window_title, {}) ==
                mint_ink::FocusedApp::DECKCRAFT ||
            presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT ||
            mint_ink::GlobalHotkeys::detect_focused_app(platform_session.display()) ==
                mint_ink::FocusedApp::DECKCRAFT;
        if (is_deckcraft && detected_document_path_valid &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            mint_ink::DeckCraftSlideSelection native_selection;
            if (mint_ink::DeckCraftAdapter::query_selection(
                    presentation.document().file_path, native_selection)) {
                apply_deckcraft_selection(native_selection, mon, viewport);
            }
        } else
#endif
        if (!is_powerpoint && run_visual_match && !visual_match_suspended() &&
            page_matcher.page_count() > 0 && rw > 20 && rh > 20) {
#ifndef _WIN32
            // Once the official plugin has reported a slide, its native event
            // becomes authoritative. Visual matching remains a fallback only
            // until the first plugin event is received.
            const bool onlyoffice_slideshow_active =
                presentation_mode_active &&
                presentation_mode_app == mint_ink::FocusedApp::ONLYOFFICE;
            const bool is_onlyoffice_window =
                mint_ink::identify_presentation_host(detected->window_title, {}) ==
                    mint_ink::FocusedApp::ONLYOFFICE ||
                onlyoffice_slideshow_active;
            // The plugin is authoritative while editing. In presentation mode,
            // visual matching stays active until it reports a slideshow event
            // (older installed versions of the plugin never do).
            if (is_onlyoffice_window && onlyoffice_plugin_event_received &&
                (!onlyoffice_slideshow_active || onlyoffice_show_event_received)) {
                sync_presentation_status(true, is_pptx_document(), current_document_name());
                return;
            }
#endif
            const bool is_onlyoffice =
                mint_ink::identify_presentation_host(detected->window_title, {}) ==
                    mint_ink::FocusedApp::ONLYOFFICE ||
                (presentation_mode_active &&
                 presentation_mode_app == mint_ink::FocusedApp::ONLYOFFICE);

            // La geometría adaptativa se usa solo para ONLYOFFICE.
            // Las demás aplicaciones conservan la comparación de ventana anterior.
            // En proyección la diapositiva ocupa el monitor entero.
            bool fullscreen_projection = false;
#ifndef _WIN32
            fullscreen_projection = onlyoffice_slideshow_active;
#endif
            const mint_ink::MonitorRect capture_rect = fullscreen_projection
                ? mon
                : mint_ink::MonitorRect{
                      mon.name, mon.x + rx, mon.y + ry, rw, rh, mon.primary};
            cairo_surface_t* capture = platform_session.capture_root_rect(capture_rect);
            if (capture) {
                cairo_surface_flush(capture);
                const auto* pixels = cairo_image_surface_get_data(capture);
                const int capture_w = cairo_image_surface_get_width(capture);
                const int capture_h = cairo_image_surface_get_height(capture);
                const int stride = cairo_image_surface_get_stride(capture);
                std::optional<int> matched;
                if (fullscreen_projection) {
                    matched = page_matcher.match_page_fullscreen(
                        pixels, capture_w, capture_h, stride);
                } else if (is_onlyoffice) {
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

        sync_presentation_status(true, is_pptx_document(), current_document_name());
    };

#ifdef _WIN32
    // Consulta inmediata, para cuando no se puede seguir sin el resultado.
    auto detect_and_sync_presentation = [&](bool run_visual_match) {
        if (save_prompt_open) return;
        ++host_sync_generation;
        apply_host_snapshot(run_visual_match, take_host_snapshot(
            platform_session.canvas_window(), toolbar.native_window_id(), false));
    };

    // Sondeo en segundo plano: como mucho uno a la vez, y espaciado según lo
    // que tarde PowerPoint para no saturarlo.
    bool host_poll_running = false;
    bool host_poll_requested = false;
    gint64 next_host_poll_ms = 0;
    std::function<void(const HostSnapshot&, unsigned, gint64)> finish_host_poll;
    auto start_host_poll = [&]() {
        if (save_prompt_open) return;
        if (host_poll_running) {
            host_poll_requested = true;
            return;
        }
        host_poll_running = true;
        host_poll_requested = false;
        struct PollResult {
            HostSnapshot snapshot;
            std::function<void(const HostSnapshot&)> apply;
        };
        auto* result = new PollResult;
        result->apply = [&finish_host_poll, generation = host_sync_generation,
                         started = mint_ink::TimerEngine::monotonic_now_ms()](
                            const HostSnapshot& snapshot) {
            finish_host_poll(snapshot, generation, started);
        };
        const auto work = [result, canvas_win = platform_session.canvas_window(),
                           toolbar_win = toolbar.native_window_id()]() {
            const bool com_ready =
                SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
            try {
                result->snapshot = take_host_snapshot(canvas_win, toolbar_win, true);
            } catch (const std::exception& e) {
                result->snapshot = {};
                result->snapshot.diagnostic = e.what();
            }
            if (com_ready) CoUninitialize();
            g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer data) -> gboolean {
                std::unique_ptr<PollResult> done(static_cast<PollResult*>(data));
                done->apply(done->snapshot);
                return G_SOURCE_REMOVE;
            }, result, nullptr);
        };
        try {
            // Separado: si PowerPoint no responde no debe impedir cerrar la barra.
            std::thread(work).detach();
        } catch (const std::system_error&) {
            delete result;
            host_poll_running = false;
        }
    };
    finish_host_poll = [&](const HostSnapshot& snapshot, unsigned generation, gint64 started) {
        const auto now = mint_ink::TimerEngine::monotonic_now_ms();
        host_poll_running = false;
        next_host_poll_ms = now + std::min<gint64>(now - started, 2000);
        // Un resultado anterior a un trazo podría asignarlo a otra diapositiva.
        if (generation == host_sync_generation && !canvas.active_stroke().has_value()) {
            apply_host_snapshot(true, snapshot);
        }
        if (host_poll_requested) start_host_poll();
    };
#endif

    auto schedule_presentation_resync = [&]() {
        // Reintentar mientras exista un trazo activo: no descartar el cambio
        // de diapositiva por una coincidencia temporal con pointer-down/move.
        struct ResyncTask {
            mint_ink::CanvasState* canvas{nullptr};
            std::function<void()> callback;
            int attempts{0};
        };
        auto* task = new ResyncTask{&canvas, [&]() {
#ifdef _WIN32
            start_host_poll();
#else
            detect_and_sync_presentation(true);
#endif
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

    auto switch_presentation_page_directly = [&](int page) {
        if (!presentation.has_document()) return;
        const auto mon = platform_session.current_monitor();
        const auto& doc = presentation.document();
        const auto viewport = make_document_viewport(doc, mon);
        presentation.switch_page(
            page, canvas, mon.width, mon.height,
            viewport.x, viewport.y, viewport.width, viewport.height);
        sync_presentation_status(true, is_pptx_document(), doc.display_name);
        redraw_canvas();
    };

    auto navigate_presentation_page = [&](int delta) {
        if (!presentation.has_document()) return;
#ifdef _WIN32
        if (mint_ink::identify_presentation_host(
                presentation.document().window_title, presentation.document().window_class) == mint_ink::FocusedApp::POWERPOINT) {
            schedule_presentation_resync();
            return;
        }
#endif
        if (page_matcher.page_count() == 0) {
            switch_presentation_page_directly(presentation.current_page() + delta);
        } else {
            schedule_presentation_resync();
        }
    };

    ui_cbs.on_prev_slide = [&]() {
        if (new_slide_in_progress) return;
#ifdef _WIN32
        mint_ink::GlobalHotkeys::send_virtual_key(VK_PRIOR);
#else
        mint_ink::GlobalHotkeys::send_key_xtest(platform_session.display(), XK_Prior);
#endif
        navigate_presentation_page(-1);
    };
    ui_cbs.on_next_slide = [&]() {
        if (new_slide_in_progress) return;
#ifdef _WIN32
        mint_ink::GlobalHotkeys::send_virtual_key(VK_NEXT);
#else
        mint_ink::GlobalHotkeys::send_key_xtest(platform_session.display(), XK_Next);
#endif
        navigate_presentation_page(1);
    };
    auto focused_app = [&]() -> mint_ink::FocusedApp {
#ifdef _WIN32
        return mint_ink::GlobalHotkeys::detect_focused_app();
#else
        return mint_ink::GlobalHotkeys::detect_focused_app(platform_session.display());
#endif
    };

    // Confirma la selección nativa del host justo antes de iniciar tinta.
    // Así el canvas anterior se guarda en su página y el nuevo trazo no se
    // etiqueta con un índice desactualizado.
    auto sync_host_selection_before_ink = [&]() -> bool {
#ifdef _WIN32
        if (!presentation.has_document()) return true;
        const bool is_powerpoint_session =
            mint_ink::identify_presentation_host(
                presentation.document().window_title, presentation.document().window_class) ==
            mint_ink::FocusedApp::POWERPOINT;
        if (!is_powerpoint_session) return true;
        if (!detected_document_path_valid ||
            presentation.document().file_path != detected_document_path ||
            presentation.document().native_window_id == 0) {
            std::cerr << "Mint Ink: no se pudo vincular la ventana PowerPoint con el documento; "
                         "se canceló el inicio del trazo.\\n";
            return false;
        }

        mint_ink::PowerPointSlideSelection native_selection;
        std::string selection_error;
        ++host_sync_generation;
        if (!mint_ink::query_open_powerpoint_slide_selection(
                mint_ink::path_from_utf8(presentation.document().file_path),
                presentation.document().native_window_id,
                native_selection, &selection_error, true)) {
            powerpoint_selection_confirmed = false;
            std::cerr << "Mint Ink: PowerPoint no confirmó la diapositiva activa; "
                      << "se canceló el inicio del trazo: " << selection_error << "\\n";
            return false;
        }
        powerpoint_selection_confirmed = true;
        const auto mon = platform_session.current_monitor();
        const auto& doc = presentation.document();
        const auto viewport = make_document_viewport(doc, mon);
        apply_host_slide_selection(
            native_selection.page_number, native_selection.slide_ids, mon, viewport);
        sync_presentation_status(true, is_pptx_document(), doc.display_name);
        return true;
#else
        if (!presentation.has_document()) return true;
        const bool is_deckcraft_session =
            detected_document_is_deckcraft ||
            mint_ink::identify_presentation_host(
                presentation.document().window_title, {}) == mint_ink::FocusedApp::DECKCRAFT ||
            presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT ||
            focused_app() == mint_ink::FocusedApp::DECKCRAFT;
        if (!is_deckcraft_session ||
            presentation.document().format != mint_ink::DocumentFormat::PPTX ||
            !detected_document_path_valid ||
            presentation.document().file_path != detected_document_path) {
            return true;
        }

        mint_ink::DeckCraftSlideSelection native_selection;
        if (!mint_ink::DeckCraftAdapter::query_selection(
                presentation.document().file_path, native_selection)) {
            std::cerr << "Mint Ink Toolbar: no se pudo confirmar la diapositiva activa de DeckCraft; "
                         "se canceló el inicio del trazo para evitar asignarlo a otra página.\\n";
            show_desktop_notification(
                "No se pudo identificar la diapositiva",
                "DeckCraft no confirmó la selección actual. Vuelve a intentarlo cuando la diapositiva esté activa.",
                "dialog-warning");
            return false;
        }

        const auto mon = platform_session.current_monitor();
        const auto& doc = presentation.document();
        const auto viewport = make_document_viewport(doc, mon);
        apply_deckcraft_selection(native_selection, mon, viewport);
        sync_presentation_status(true, true, doc.display_name);
        return true;
#endif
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
    };    auto send_next_slide_key = [&]() {
#ifdef _WIN32
        mint_ink::GlobalHotkeys::send_virtual_key(VK_NEXT);
#else
        mint_ink::GlobalHotkeys::send_key_xtest(platform_session.display(), XK_Next);
#endif
    };

#ifndef _WIN32
    // Atiende eventos mientras espera a un editor. save_prompt_open pausa el
    // dibujo y la detección, igual que mientras se muestra un aviso.
    auto wait_with_events = [](std::chrono::milliseconds timeout,
                               const std::function<bool()>& done) -> bool {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (!done()) {
            if (std::chrono::steady_clock::now() >= deadline) return false;
            while (g_main_context_iteration(nullptr, FALSE)) {
            }
            g_usleep(20000);
        }
        return true;
    };

    enum class EditorSave { SAVED, FAILED, UNAVAILABLE };
    // Inserta los trazos en la presentación abierta, la guarda y los retira de
    // la pizarra solo cuando están confirmados en el archivo.
    auto save_ink_in_editor = [&](mint_ink::FocusedApp host) -> EditorSave {
        (void)canvas.end_stroke();
        pointer_is_down = false;
        sync_current_presentation_page();
        const std::string path = presentation.document().file_path;

        std::string error;
        mint_ink::InkLayerFiles files;
        const auto plans = mint_ink::plan_ink_layers(
            presentation, stroke_slide_rects, current_slide_rect(), &error);
        const bool ready = plans && files.render(*plans, &error);
        if (!ready && host == mint_ink::FocusedApp::ONLYOFFICE) {
            // Un complemento anterior no informa identidad ni posición.
            std::cerr << "Mint Ink: [SAVE] sin inserción en ONLYOFFICE: " << error << "\n";
            return EditorSave::UNAVAILABLE;
        }

        auto result = EditorSave::FAILED;
        if (ready) {
            const SavingScope progress(toolbar, save_prompt_open);
            if (host == mint_ink::FocusedApp::DECKCRAFT) {
                if (run_without_blocking_ui([&]() {
                        return mint_ink::DeckCraftAdapter::insert_ink_and_save(
                            path, files.layers(), &error);
                    })) {
                    result = EditorSave::SAVED;
                }
            } else {
                using InsertResult = mint_ink::OnlyOfficeAdapter::InsertResult;
                switch (onlyoffice_adapter.insert_ink_and_save(
                    path, files.layers(), wait_with_events, &error)) {
                    case InsertResult::SAVED: result = EditorSave::SAVED; break;
                    case InsertResult::PLUGIN_UNAVAILABLE: result = EditorSave::UNAVAILABLE; break;
                    case InsertResult::FAILED: break;
                }
            }
        }

        if (result == EditorSave::SAVED) {
            const auto saved_ids = mint_ink::stroke_ids(*plans);
            presentation.remove_annotations(saved_ids, canvas);
            for (const auto& id : saved_ids) stroke_slide_rects.erase(id);
            pending_notified.erase(path);
            redraw_canvas();
            show_desktop_notification(
                "Presentación guardada",
                saved_ids.empty()
                    ? "La presentación se guardó. No había trazos nuevos."
                    : "Los trazos ya están en la presentación y se limpiaron de la pizarra.",
                "document-save");
        } else if (result == EditorSave::FAILED) {
            std::cerr << "Mint Ink: [SAVE] inserción fallida: " << error << "\n";
            show_desktop_notification("No se guardaron los trazos", error.c_str(), "dialog-error");
        }
        return result;
    };
#endif

    auto save_presentation = [&]() -> bool {
        if (save_prompt_open) return false;
        std::cerr << "Mint Ink: [SAVE] clic recibido; iniciando sincronización del documento.\\n";
        detect_and_sync_presentation(true);

        const bool has_session_document = presentation.has_document();
        if (has_session_document &&
            !mint_ink::can_save_annotations(presentation.document().format)) {
            show_desktop_notification(
                "Guardado no disponible",
                "Esta versión no guarda anotaciones en documentos PDF.",
                "dialog-information");
            return false;
        }
#ifdef _WIN32
        if (has_session_document &&
            mint_ink::identify_presentation_host(
                presentation.document().window_title, presentation.document().window_class) == mint_ink::FocusedApp::POWERPOINT &&
            !powerpoint_selection_confirmed) {
            std::cerr << "Mint Ink: [SAVE] cancelado: PowerPoint no confirmó la diapositiva activa.\\n";
            show_desktop_notification(
                "No se pudo identificar la diapositiva",
                "PowerPoint no confirmó la diapositiva activa. No se guardaron las anotaciones para evitar asignarlas a otra diapositiva.",
                "dialog-warning");
            return false;
        }
#endif
        std::cerr << "Mint Ink: [SAVE] detección finalizada"
                  << "; detected_document_available=" << detected_document_available
                  << "; detected_document_path_valid=" << detected_document_path_valid
                  << "; session_has_document=" << has_session_document
                  << "; detected_path=\"" << detected_document_path << "\"";
        if (has_session_document) {
            std::cerr << "; session_path=\"" << presentation.document().file_path << "\""
                      << "; format=" << static_cast<int>(presentation.document().format)
                      << "; current_page=" << presentation.current_page()
                      << "; total_pages=" << presentation.total_pages()
                      << "; annotated_pages=" << presentation.pages().size()
                      << "; has_annotations=" << presentation.has_any_annotations();
        }
        std::cerr << "\\n";

        // Nunca exportar usando una sesión anterior si la ventana visible no
        // pudo vincularse inequívocamente a su archivo local.
        if (!detected_document_available || !detected_document_path_valid ||
            !has_session_document ||
            presentation.document().file_path != detected_document_path) {
            std::cerr << "Mint Ink: [SAVE] cancelado: no se confirmó la ruta del documento activo.\\n";
            show_desktop_notification(
                "No se pudo confirmar el archivo",
                "DeckCraft/el editor está visible, pero Mint Ink no pudo confirmar "
                "la ruta del PPTX activo. No se guardó para evitar modificar otro archivo.",
                "dialog-warning");
            return false;
        }
        if (!has_session_document) {
            std::cerr << "Mint Ink: [SAVE] cancelado: no hay documento en PresentationSession.\\n";
            show_desktop_notification("Sin documento", "No se detectó ningún PDF o PPTX en pantalla.", "dialog-warning");
            return false;
        }
#ifndef _WIN32
        const bool deckcraft_save_target =
            detected_document_is_deckcraft ||
            focused_app() == mint_ink::FocusedApp::DECKCRAFT ||
            (presentation_mode_active &&
             presentation_mode_app == mint_ink::FocusedApp::DECKCRAFT);
        if (deckcraft_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            mint_ink::DeckCraftSlideSelection native_selection;
            if (!mint_ink::DeckCraftAdapter::query_selection(
                    presentation.document().file_path, native_selection)) {
                show_desktop_notification(
                    "No se pudo identificar la diapositiva",
                    "DeckCraft no confirmó la selección actual. No se guardaron los trazos para evitar asignarlos a otra diapositiva.",
                    "dialog-warning");
                return false;
            }
            const auto mon = platform_session.current_monitor();
            const auto viewport = make_document_viewport(presentation.document(), mon);
            apply_deckcraft_selection(native_selection, mon, viewport);
            return save_ink_in_editor(mint_ink::FocusedApp::DECKCRAFT) == EditorSave::SAVED;
        }

        const bool onlyoffice_title_match =
            mint_ink::identify_presentation_host(
                presentation.document().window_title, {}) == mint_ink::FocusedApp::ONLYOFFICE;
        const bool onlyoffice_save_target =
            focused_app() == mint_ink::FocusedApp::ONLYOFFICE ||
            onlyoffice_title_match ||
            (presentation_mode_active &&
             presentation_mode_app == mint_ink::FocusedApp::ONLYOFFICE);
        if (onlyoffice_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            if (mint_ink::DocumentDetector::is_slideshow_visible(platform_session.display())) {
                // ONLYOFFICE no edita el documento mientras lo proyecta.
                save_when_slideshow_ends = true;
                show_desktop_notification(
                    "Se guardará al salir de la presentación",
                    "ONLYOFFICE no permite añadir los trazos mientras proyecta. "
                    "Seguirán en la pizarra hasta entonces.",
                    "dialog-information");
                return false;
            }
            const auto result = save_ink_in_editor(mint_ink::FocusedApp::ONLYOFFICE);
            if (result != EditorSave::UNAVAILABLE) return result == EditorSave::SAVED;
            show_desktop_notification(
                "Los trazos no se mostrarán aún en ONLYOFFICE",
                "El complemento Mint Ink Slide Sync no respondió. Los trazos se guardarán en el "
                "archivo y seguirán en la pizarra. Actualiza el complemento y reinicia ONLYOFFICE.",
                "dialog-warning");
        }
        if (onlyoffice_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX &&
            page_matcher.page_count() == 0) {
            show_desktop_notification(
                "No se pudo identificar la diapositiva",
                "Mint Ink no pudo generar las miniaturas con el motor de ONLYOFFICE. "
                "No se guardaron los trazos para evitar asignarlos a una diapositiva incorrecta.",
                "dialog-error");
            return false;
        }
#endif
        // Lo mantienen abierto el Ctrl+S de ONLYOFFICE y la exportación.
        std::optional<SavingScope> progress;
#ifndef _WIN32
        if (onlyoffice_save_target &&
            presentation.document().format == mint_ink::DocumentFormat::PPTX) {
            progress.emplace(toolbar, save_prompt_open);
            std::string onlyoffice_path = presentation.document().file_path;
            const auto save_result = mint_ink::OnlyOfficeAdapter::request_save_and_wait(
                onlyoffice_path,
                [&]() { send_shortcut("Control+S", "Control+s"); },
                presentation.total_pages(),
                std::chrono::milliseconds{8000},
                [&]() {
                    (void)wait_with_events(std::chrono::milliseconds{100}, [] { return false; });
                });
            if (!save_result.success) {
                show_desktop_notification(
                    "No se confirmó el guardado de ONLYOFFICE",
                    save_result.message.c_str(),
                    "dialog-error");
                return false;
            }
            if (!save_result.file_changed) {
                show_desktop_notification(
                    "ONLYOFFICE: archivo sin cambios detectables",
                    save_result.message.c_str(),
                    "dialog-information");
            }
        }
#endif
        sync_current_presentation_page();

#ifdef _WIN32
        const bool powerpoint_save_target =
            mint_ink::identify_presentation_host(
                presentation.document().window_title,
                presentation.document().window_class) == mint_ink::FocusedApp::POWERPOINT;
        if (powerpoint_save_target &&
            (presentation.document().format == mint_ink::DocumentFormat::PPTX ||
             presentation.document().format == mint_ink::DocumentFormat::PPTM)) {
            std::string powerpoint_error;
            std::cerr << "Mint Ink: [SAVE] usando guardado COM de PowerPoint; "
                         "el documento permanecerá abierto.\\n";
            toolbar.set_save_in_progress(true);
            // Paint the progress state before entering the synchronous COM call.
            while (gtk_events_pending()) {
                gtk_main_iteration();
            }
            const bool powerpoint_save_ok =
                mint_ink::save_open_powerpoint_annotations(
                    presentation, &powerpoint_error);
            toolbar.set_save_in_progress(false);
            while (gtk_events_pending()) {
                gtk_main_iteration();
            }
            if (powerpoint_save_ok) {
                // PowerPoint confirmed persistence. Clear the virtual board and
                // the session snapshot so the same ink is not shown twice and
                // the next save contains only newly drawn strokes.
                presentation.clear_saved_annotations(canvas);
                redraw_canvas();
                std::cerr << "Mint Ink: [SAVE] guardado COM confirmado por PowerPoint; "
                             "pizarra virtual limpiada.\\n";
                show_desktop_notification(
                    "Presentación guardada",
                    "Las anotaciones se guardaron en PowerPoint y se limpiaron de la pizarra virtual.",
                    "document-save");
                return true;
            } else {
                std::cerr << "Mint Ink: [SAVE] guardado COM fallido; error=\""
                          << powerpoint_error << "\".\\n";
                show_desktop_notification(
                    "Error al guardar en PowerPoint",
                    powerpoint_error.c_str(),
                    "dialog-error");
            }
            return false;
        }
#endif

        std::cerr << "Mint Ink: [SAVE] preparando exportación"
                  << "; path=\"" << presentation.document().file_path << "\""
                  << "; format=" << static_cast<int>(presentation.document().format)
                  << "; current_page=" << presentation.current_page()
                  << "; total_pages=" << presentation.total_pages()
                  << "; annotated_pages=" << presentation.pages().size()
                  << "; has_annotations=" << presentation.has_any_annotations()
                  << ".\\n";

        std::filesystem::path saved_path;
        std::string err;
        std::cerr << "Mint Ink: [SAVE] invocando PresentationExporter::export_annotated().\\n";
        if (!progress) progress.emplace(toolbar, save_prompt_open);
        const bool export_ok = run_without_blocking_ui([&]() {
            return mint_ink::PresentationExporter::export_annotated(
                presentation, &saved_path, &err);
        });
        progress.reset();
        if (export_ok) {
            presentation.mark_annotations_saved(canvas);
            pending_notified.erase(presentation.document().file_path);
            std::cerr << "Mint Ink: [SAVE] exportación correcta; saved_path=\""
                      << saved_path.string() << "\".\\n";
            show_desktop_notification("Presentación guardada", saved_path.string().c_str(), "document-save");
        } else {
            std::cerr << "Mint Ink: [SAVE] exportación fallida; error=\"" << err << "\".\\n";
            show_desktop_notification("Error al guardar", err.c_str(), "dialog-error");
        }
        return export_ok;
    };
    ui_cbs.on_save_presentation = [&]() {
        (void)save_presentation();
    };

    // Devuelve false si no se debe iniciar la presentación.
    auto confirm_before_presentation = [&]() -> bool {
        if (!presentation.has_unsaved_annotations(canvas)) return true;
        switch (ask_save(mint_ink::SavePromptReason::BEFORE_PRESENTATION,
                         presentation.document().display_name)) {
            case mint_ink::SavePromptChoice::SAVE: return save_presentation();
            case mint_ink::SavePromptChoice::SKIP: return true;
            case mint_ink::SavePromptChoice::CANCEL: break;
        }
        return false;
    };

    auto prompt_on_slideshow_change = [&](mint_ink::SavePromptReason reason) {
        // Si además se cerró el documento, avisa check_document_closed.
        if (save_prompt_open || close_prompt_pending ||
            !presentation.has_unsaved_annotations(canvas) ||
            !is_document_open(presentation.document())) {
            return;
        }
        if (reason == mint_ink::SavePromptReason::AFTER_PRESENTATION &&
            std::exchange(save_when_slideshow_ends, false)) {
            (void)save_presentation();
            return;
        }
        if (ask_save(reason, presentation.document().display_name) ==
            mint_ink::SavePromptChoice::SAVE) {
            (void)save_presentation();
        }
    };

    // Da tiempo a que la ventana se asiente antes de preguntar y guardar.
    constexpr guint kSlideshowSettleMs = 800;
    auto schedule_slideshow_prompt = [&](mint_ink::SavePromptReason reason) {
        run_later(kSlideshowSettleMs, [&prompt_on_slideshow_change, reason]() {
            prompt_on_slideshow_change(reason);
        });
    };

    auto is_slideshow_active = [&]() -> bool {
#ifdef _WIN32
        return mint_ink::DocumentDetector::is_slideshow_visible();
#else
        if (mint_ink::DocumentDetector::is_slideshow_visible(platform_session.display())) {
            return true;
        }
        return presentation.has_document() &&
               mint_ink::identify_presentation_host(
                   presentation.document().window_title, {}) ==
                   mint_ink::FocusedApp::DECKCRAFT &&
               mint_ink::DeckCraftAdapter::is_presenting();
#endif
    };

    auto is_slideshow_focused = [&]() -> bool {
#ifdef _WIN32
        return mint_ink::DocumentDetector::is_slideshow_focused();
#else
        if (mint_ink::DocumentDetector::is_slideshow_focused(platform_session.display())) {
            return true;
        }
        return focused_app() == mint_ink::FocusedApp::DECKCRAFT &&
               mint_ink::DeckCraftAdapter::is_presenting();
#endif
    };

    // Escape solo se retiene con la proyección enfocada y trazos pendientes.
    auto sync_exit_guard = [&]() {
        if (save_prompt_open) return;
        hotkeys.set_escape_guard(
            !new_slide_in_progress && !close_prompt_pending &&
            presentation.has_unsaved_annotations(canvas) && is_slideshow_focused());
    };

    // Salida pedida con Escape o con la barra: se pregunta antes de salir.
    auto request_slideshow_exit = [&]() {
        if (save_prompt_open || close_prompt_pending) return;
        auto choice = mint_ink::SavePromptChoice::SKIP;
        if (presentation.has_unsaved_annotations(canvas)) {
            choice = save_when_slideshow_ends
                ? mint_ink::SavePromptChoice::SAVE
                : ask_save(mint_ink::SavePromptReason::BEFORE_EXIT,
                           presentation.document().display_name);
            if (choice == mint_ink::SavePromptChoice::CANCEL) return;
        }
        save_when_slideshow_ends = false;
        hotkeys.set_escape_guard(false);
        slideshow_exit_expected_until_ms =
            mint_ink::TimerEngine::monotonic_now_ms() + kSlideshowExitGraceMs;
        send_shortcut("Escape", "Escape");
        reset_presentation_mode();
        // Se guarda ya en el editor, donde todas las aplicaciones pueden hacerlo.
        if (choice == mint_ink::SavePromptChoice::SAVE) {
            run_later(kSlideshowSettleMs, [&save_presentation]() {
                (void)save_presentation();
            });
        }
    };

    // Fuera del manejador de la tecla: el diálogo abre su propio bucle.
#ifdef _WIN32
    auto on_guarded_escape = [&]() {
        if (!save_prompt_open) run_later(0, request_slideshow_exit);
    };
#else
    // El Escape simulado se ignora mientras la tecla real siga pulsada, y con
    // el guardado ya programado no hay un diálogo que dé tiempo a soltarla.
    std::function<void()> exit_when_escape_released = [&]() {
        if (mint_ink::GlobalHotkeys::is_key_down(platform_session.display(), XK_Escape)) {
            run_later(30, exit_when_escape_released);
        } else {
            request_slideshow_exit();
        }
    };
    auto on_guarded_escape = [&]() {
        if (!save_prompt_open) run_later(0, exit_when_escape_released);
    };
#endif

    // Cubre lo que no pasa por la barra: teclado y botones del propio editor.
    auto track_slideshow = [&]() {
        const auto now = mint_ink::TimerEngine::monotonic_now_ms();
        const auto change = slideshow_presence.update(is_slideshow_active());
        if (new_slide_in_progress) {
            slideshow_entry_expected_until_ms = now + kSlideshowEntryGraceMs;
            slideshow_exit_expected_until_ms = now + kSlideshowExitGraceMs;
            return;
        }
        if (change == mint_ink::PresenceChange::APPEARED) {
            // Aunque se inicie desde ONLYOFFICE, la barra debe saberlo para poder
            // añadir diapositivas, que exige salir y volver a presentar.
            if (focused_app() == mint_ink::FocusedApp::ONLYOFFICE) {
                presentation_mode_active = true;
                presentation_mode_app = mint_ink::FocusedApp::ONLYOFFICE;
                toolbar.sync_presentation_mode(true);
            }
            if (now < slideshow_entry_expected_until_ms) {
                slideshow_entry_expected_until_ms = 0;
                return;
            }
            schedule_slideshow_prompt(mint_ink::SavePromptReason::PRESENTATION_STARTED);
        } else if (change == mint_ink::PresenceChange::DISAPPEARED) {
            reset_presentation_mode();
            if (now < slideshow_exit_expected_until_ms) {
                slideshow_exit_expected_until_ms = 0;
                return;
            }
            schedule_slideshow_prompt(mint_ink::SavePromptReason::AFTER_PRESENTATION);
        }
    };

    auto confirm_quit_pending = [&](const std::string& path) -> bool {
        const auto parked = presentation.pending_session(path);
        if (!parked) return true;
        const auto reason = is_document_open(parked->document())
            ? mint_ink::SavePromptReason::QUIT_DOCUMENT_OPEN
            : mint_ink::SavePromptReason::QUIT;
        switch (ask_save(reason, parked->document().display_name)) {
            case mint_ink::SavePromptChoice::SAVE:
                if (!save_session_to_file(*parked)) return false;
                presentation.discard_pending(path);
                return true;
            case mint_ink::SavePromptChoice::SKIP: return true;
            case mint_ink::SavePromptChoice::CANCEL: break;
        }
        return false;
    };

    // Devuelve false si el usuario cancela la salida o falla un guardado.
    auto confirm_quit = [&]() -> bool {
        detect_and_sync_presentation(false);
        if (close_prompt_pending) return false;
        if (presentation.has_unsaved_annotations(canvas)) {
            const bool on_screen =
                detected_document_available && detected_document_path_valid &&
                detected_document_path == presentation.document().file_path;
            const auto reason = !on_screen && is_document_open(presentation.document())
                ? mint_ink::SavePromptReason::QUIT_DOCUMENT_OPEN
                : mint_ink::SavePromptReason::QUIT;
            const auto choice = ask_save(reason, presentation.document().display_name);
            if (choice == mint_ink::SavePromptChoice::CANCEL) return false;
            if (choice == mint_ink::SavePromptChoice::SAVE) {
                if (on_screen) {
                    if (!save_presentation()) return false;
                } else {
                    sync_current_presentation_page();
                    if (!save_session_to_file(presentation)) return false;
                    presentation.mark_annotations_saved(canvas);
                }
            }
        }
        for (const auto& path : presentation.pending_documents()) {
            if (!confirm_quit_pending(path)) return false;
        }
        return true;
    };

    ui_cbs.on_start_presentation = [&](bool from_current_slide) {
        if (new_slide_in_progress || save_prompt_open) return;
        const mint_ink::FocusedApp app = focused_app();
        // Con la proyección delante, el botón sale de ella aunque se haya iniciado
        // desde el teclado o desde el propio editor.
        if ((presentation_mode_active && app == presentation_mode_app) ||
            is_slideshow_focused()) {
            request_slideshow_exit();
            return;
        }
        if (!mint_ink::supports_presentation_mode(app)) {
            show_desktop_notification(
                "Modo presentación",
                "Enfoca PowerPoint, OnlyOffice, LibreOffice Impress o DeckCraft para iniciar o salir de la presentación.",
                "dialog-warning");
            return;
        }
        if (!confirm_before_presentation()) return;
        slideshow_entry_expected_until_ms =
            mint_ink::TimerEngine::monotonic_now_ms() + kSlideshowEntryGraceMs;
        // Si el foco cambió de aplicación, se inicia la presentación en la nueva.
        presentation_mode_active = true;
        presentation_mode_app = app;
        const char* shortcut =
            mint_ink::presentation_start_shortcut(app, from_current_slide);
        send_shortcut(shortcut, shortcut);
        toolbar.sync_presentation_mode(true);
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
            const auto viewport = make_document_viewport(doc, mon);
            rx = viewport.x;
            ry = viewport.y;
            rw = viewport.width;
            rh = viewport.height;
        }
        // Las miniaturas siguen siendo las del archivo anterior: durante la
        // transición no deben sobreescribir el índice que acabamos de fijar.
        visual_match_suspended_until_ms =
            mint_ink::TimerEngine::monotonic_now_ms() + 600 + 400 +
            (nav_steps > 0 ? 900 + nav_steps * 150 : 0) + 3000;

        hotkeys.set_escape_guard(false);
        send_shortcut("Escape", "Escape");
        run_later(600, [&, app, create, has_annotatable_doc, mon, rx, ry, rw, rh,
                        initial_target]() mutable {
            create();
            int target_page = initial_target;
            if (has_annotatable_doc) {
                target_page = presentation.insert_page_after_current(
                    canvas, mon.width, mon.height, rx, ry, rw, rh);
                sync_presentation_status(true, is_pptx_document(), current_document_name());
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
    ui_cbs.on_adjust_page = [&](int delta) {
        if (!presentation.has_document()) return;
        switch_presentation_page_directly(presentation.current_page() + delta);
    };
    ui_cbs.on_timer_toggle_start_pause = [&]() {
        toggle_timer_and_sync_ui();
    };
    ui_cbs.on_timer_reset = [&]() {
        reset_timer_and_sync_ui();
    };
    ui_cbs.on_timer_configured = [&](mint_ink::TimerMode m, uint32_t sec) {
        timer.configure(m, sec);
        persist_timer_configuration_and_sync_ui(m, sec);
    };
    ui_cbs.on_timer_visibility_changed = [&](bool visible) {
        timer.set_visible(visible);
        cfg.timer.visible_in_toolbar = visible;
        save_config_and_sync_overlay_ui();
    };
    ui_cbs.on_timer_config_visibility = [&](bool open) {
        timer_hud.set_suspended(open);
        if (!open) {
            sync_timer_ui();
        }
    };
    ui_cbs.on_orientation_changed = [&](mint_ink::Orientation ori) {
        cfg.ui.orientation = ori;
        save_config_and_sync_overlay_ui();
    };
    ui_cbs.on_collapsed_changed = [&](bool col) {
        cfg.ui.collapsed = col;
        save_config_and_sync_overlay_ui();
    };
    ui_cbs.on_moved = [&](int x, int y, int, int) {
        cfg.ui.toolbar_x = x;
        cfg.ui.toolbar_y = y;
        (void)config_mgr.save(cfg);
        relocate_overlay_to_toolbar_monitor();
        sync_overlay_interactivity();
        sync_timer_ui();
    };
    ui_cbs.on_quit = [&]() {
        if (quitting || save_prompt_open || close_prompt_pending) return;
        if (confirm_quit()) quit_cleanly();
    };
    ui_cbs.on_destroyed = quit_cleanly;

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
        if (!save_prompt_open && !canvas.active_stroke().has_value()) {
            track_slideshow();
#ifdef _WIN32
            if (!host_poll_running &&
                mint_ink::TimerEngine::monotonic_now_ms() >= next_host_poll_ms) {
                start_host_poll();
            }
#else
            detect_and_sync_presentation(true);
#endif
            watch_pending_documents();
            sync_exit_guard();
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
        if (save_prompt_open) return;
        if (ev.type == mint_ink::PointerEventType::DOWN) {
            const auto incoming_tool = canvas.active_tool();
            if ((incoming_tool == mint_ink::ToolType::PEN ||
                 incoming_tool == mint_ink::ToolType::HIGHLIGHTER ||
                 incoming_tool == mint_ink::ToolType::ERASER_STROKE) &&
                !sync_host_selection_before_ink()) {
                return;
            }

            // ONLYOFFICE no ofrece aquí una API pública de selección como
            // DeckCraft. Revalidamos visualmente la diapositiva justo antes
            // del primer punto de tinta, además del sondeo periódico.
            // Se identifica por el documento ya vinculado, sin alterar el
            // camino de selección nativa de DeckCraft.
            if (presentation.has_document() &&
                presentation.document().format == mint_ink::DocumentFormat::PPTX) {
                if (mint_ink::identify_presentation_host(
                        presentation.document().window_title, {}) ==
                    mint_ink::FocusedApp::ONLYOFFICE) {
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
#ifndef _WIN32
                if (const auto rect = current_slide_rect(); rect && canvas.active_stroke()) {
                    stroke_slide_rects[canvas.active_stroke()->id] = *rect;
                }
#endif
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
                sync_exit_guard();
            }
        }
    };

    auto on_hotkey_action = [&](mint_ink::HotkeyAction act) {
        if (save_prompt_open) return;
        switch (act) {
            case mint_ink::HotkeyAction::TOGGLE_OVERLAY:
                set_tool_and_sync_overlay(canvas.active_tool() == mint_ink::ToolType::PASSTHROUGH
                                              ? mint_ink::ToolType::PEN
                                              : mint_ink::ToolType::PASSTHROUGH);
                break;
            case mint_ink::HotkeyAction::TOOL_PASSTHROUGH:
                set_tool_and_sync_overlay(mint_ink::ToolType::PASSTHROUGH);
                break;
            case mint_ink::HotkeyAction::TOOL_PEN:
                set_tool_and_sync_overlay(mint_ink::ToolType::PEN);
                break;
            case mint_ink::HotkeyAction::TOOL_HIGHLIGHTER:
                set_tool_and_sync_overlay(mint_ink::ToolType::HIGHLIGHTER);
                break;
            case mint_ink::HotkeyAction::TOOL_LASER:
                set_tool_and_sync_overlay(mint_ink::ToolType::LASER);
                break;
            case mint_ink::HotkeyAction::TOOL_ERASER:
                set_tool_and_sync_overlay(mint_ink::ToolType::ERASER_STROKE);
                break;
            case mint_ink::HotkeyAction::CLEAR_CANVAS:
                (void)clear_canvas_and_redraw();
                break;
            case mint_ink::HotkeyAction::UNDO:
                (void)undo_and_redraw();
                break;
            case mint_ink::HotkeyAction::REDO:
                (void)redo_and_redraw();
                break;
            case mint_ink::HotkeyAction::TIMER_TOGGLE_START_PAUSE:
                toggle_timer_and_sync_ui();
                break;
            case mint_ink::HotkeyAction::TIMER_RESET:                reset_timer_and_sync_ui();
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
            if (msg == WM_HOTKEY && hotkeys.is_guarded_escape(wparam)) {
                on_guarded_escape();
                res = 0;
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
                    set_tool_and_sync_overlay(mint_ink::ToolType::PASSTHROUGH);
                    res = 0;
                    return true;
                }
                if (wparam == 'E') {
                    (void)clear_canvas_and_redraw();
                    res = 0;
                    return true;
                }
            } else if (msg == WM_DISPLAYCHANGE) {
                handle_display_configuration_changed();
            } else if (msg == WM_DWMCOMPOSITIONCHANGED) {
                refresh_compositor_state_and_redraw();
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
                if (hotkeys.is_guarded_escape(ev.xkey)) {
                    on_guarded_escape();
                } else if (!hotkeys.handle_key_event(ev.xkey)) {
                    const KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Escape) {
                        set_tool_and_sync_overlay(mint_ink::ToolType::PASSTHROUGH);
                    } else if (ks == XK_e || ks == XK_E) {
                        (void)clear_canvas_and_redraw();
                    }
                }
            } else if (ev.type == Expose && ev.xexpose.count == 0) {
                redraw_canvas();
            } else if (ev.type == platform_session.xfixes_event_base() + XFixesSelectionNotify) {
                refresh_compositor_state_and_redraw();
            } else if (ev.type == platform_session.xrandr_event_base() + RRScreenChangeNotify) {
                XRRUpdateConfiguration(&ev);
                handle_display_configuration_changed();
            }
        }
    };
    g_source_add_poll(reinterpret_cast<GSource*>(x11_src), &x11_src->poll_fd);
    g_source_attach(reinterpret_cast<GSource*>(x11_src), nullptr);
#endif

#ifndef _WIN32
    if (onlyoffice_adapter.start([&](int slide_index_zero_based,
                                                        const std::vector<std::string>& slide_ids,
                                                        bool from_slideshow, bool is_heartbeat) {
            auto* task = new std::function<void()>([&, slide_index_zero_based, slide_ids, from_slideshow, is_heartbeat]() {
                // El latido solo sirve para recuperar un estado que falta.
                if (is_heartbeat &&
                    (onlyoffice_plugin_event_received || !presentation.has_document())) {
                    return;
                }
                if (from_slideshow) onlyoffice_show_event_received = true;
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
                const auto viewport = make_document_viewport(doc, mon);
                const int rx = viewport.x;
                const int ry = viewport.y;
                const int rw = viewport.width;
                const int rh = viewport.height;
                onlyoffice_plugin_event_received = true;
                const bool remapped = presentation.switch_page_from_host(
                    target_page, slide_ids, canvas, mon.width, mon.height, rx, ry, rw, rh);
                sync_presentation_status(true, true, doc.display_name);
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
        }, [&](const std::string& title, const std::optional<mint_ink::SlideRect>& rect) {
            // Otra pestaña de ONLYOFFICE no describe el documento vinculado.
            if (!presentation.has_document() ||
                std::filesystem::path(presentation.document().file_path).filename() != title) {
                return;
            }
            host_slide_rect_ms = mint_ink::TimerEngine::monotonic_now_ms();
            deckcraft_presenting = false;
            host_slide_rect = rect;
            if (!rect) return;
            const auto mon = platform_session.current_monitor();
            host_slide_rect->x -= mon.x;
            host_slide_rect->y -= mon.y;
            host_slide_aspect = rect->width / rect->height;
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