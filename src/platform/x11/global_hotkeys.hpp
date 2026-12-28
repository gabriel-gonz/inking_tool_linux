#pragma once

#include "core/types.hpp"

#include <X11/Xlib.h>

#include <functional>
#include <string>
#include <vector>

namespace mint_ink {

enum class HotkeyAction {
    TOGGLE_OVERLAY,
    TOOL_PASSTHROUGH,
    TOOL_PEN,
    TOOL_HIGHLIGHTER,
    TOOL_LASER,
    TOOL_ERASER,
    CLEAR_CANVAS,
    UNDO,
    REDO,
    TIMER_TOGGLE_START_PAUSE,
    TIMER_RESET
};

/**
 * @brief Registers modifier-based global hotkeys via XGrabKey and sends slide keys via XTest.
 */
class GlobalHotkeys {
public:
    using ActionCallback = std::function<void(HotkeyAction)>;

    ~GlobalHotkeys();

    void register_from_config(Display* dpy, const HotkeyConfig& cfg, ActionCallback cb);
    void ungrab_all();

    bool handle_key_event(const XKeyEvent& key_ev) const;

    // Retiene Escape para preguntar antes de que la proyección lo reciba. Hay
    // que liberarlo antes de reenviar la tecla.
    void set_escape_guard(bool active);
    [[nodiscard]] bool is_guarded_escape(const XKeyEvent& key_ev) const;

    static bool send_key_xtest(Display* dpy, KeySym keysym);
    [[nodiscard]] static bool is_key_down(Display* dpy, KeySym keysym);

    /**
     * @brief Sends a key combination such as "Control+m" or "Control+Return".
     *
     * Modifiers are pressed around the final key so applications receive the
     * same events as a physical shortcut.
     */
    static bool send_combo_xtest(Display* dpy, const std::string& combo);

    /**
     * @brief Detects whether the focused window belongs to DeckCraft or WordCraft.
     */
    static FocusedApp detect_focused_app(Display* dpy);

private:
    struct BoundHotkey {
        HotkeyAction action;
        KeyCode keycode;
        unsigned int modifiers;
    };

    Display* dpy_{nullptr};
    ActionCallback callback_;
    std::vector<BoundHotkey> global_bindings_;
    KeyCode escape_guard_code_{0};  // 0 = sin retener

    void try_grab(HotkeyAction action, const std::string& combo);
};

}  // namespace mint_ink
