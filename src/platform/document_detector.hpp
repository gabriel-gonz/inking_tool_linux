#pragma once

#include "core/presentation_session.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#else
#include <X11/Xlib.h>
#endif

#include <optional>
#include <string>

namespace mint_ink {

/**
 * @brief Automatically detects the .pdf or .pptx document currently visible on screen.
 */
class DocumentDetector {
public:
#ifdef _WIN32
    [[nodiscard]] static std::optional<DetectedDocument> detect_visible_document(
        HWND own_canvas_win, HWND own_toolbar_win);
#else
    [[nodiscard]] static std::optional<DetectedDocument> detect_visible_document(
        Display* dpy, Window own_canvas_win, Window own_toolbar_win);

    // Guarda el documento activo de DeckCraft y espera a que document.inspect
    // confirme que el mismo PPTX quedó limpio (dirty=false).
    [[nodiscard]] static bool save_deckcraft_active_pptx(
        const std::string& expected_path, std::string* error_out = nullptr);
#endif
};

}  // namespace mint_ink
