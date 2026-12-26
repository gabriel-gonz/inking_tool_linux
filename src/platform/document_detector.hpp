#pragma once

#include "core/presentation_session.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#else
#include <X11/Xlib.h>
#endif

#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Automatically detects a supported presentation or PDF visible on screen.
 */
class DocumentDetector {
public:
#ifdef _WIN32
    [[nodiscard]] static std::optional<DetectedDocument> detect_visible_document(
        HWND own_canvas_win, HWND own_toolbar_win, std::string* diagnostic_out = nullptr);
#else
    [[nodiscard]] static std::optional<DetectedDocument> detect_visible_document(
        Display* dpy, Window own_canvas_win, Window own_toolbar_win);
#endif

    // Sondas para el aviso de guardado. Ante la duda responden «sigue abierta»
    // y «no hay proyección», para no interrumpir sin motivo.
#ifdef _WIN32
    [[nodiscard]] static bool is_window_open(std::uintptr_t native_window_id);
    [[nodiscard]] static bool is_slideshow_visible();
    [[nodiscard]] static bool is_slideshow_focused();
#else
    [[nodiscard]] static bool is_window_open(Display* dpy, std::uintptr_t native_window_id);
    [[nodiscard]] static bool is_slideshow_visible(Display* dpy);
    [[nodiscard]] static bool is_slideshow_focused(Display* dpy);
#endif
};

}  // namespace mint_ink
