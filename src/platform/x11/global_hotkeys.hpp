#pragma once

#include "core/types.hpp"

#include <X11/Xlib.h>

#include <functional>
#include <string>
#include <vector>

namespace mint_ink {

enum class HotkeyAction {
    TOGGLE_OVERLAY,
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

    static bool send_key_xtest(Display* dpy, KeySym keysym);

private:
    struct BoundHotkey {
        HotkeyAction action;
        KeyCode keycode;
        unsigned int modifiers;
    };

    Display* dpy_{nullptr};
    ActionCallback callback_;
    std::vector<BoundHotkey> global_bindings_;

    void try_grab(HotkeyAction action, const std::string& combo);
};

}  // namespace mint_ink
