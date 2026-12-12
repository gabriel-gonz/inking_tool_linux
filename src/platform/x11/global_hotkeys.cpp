#include "platform/x11/global_hotkeys.hpp"

#include <X11/extensions/XTest.h>
#include <X11/keysym.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace mint_ink {

namespace {

bool g_grab_error_occurred = false;

int grab_error_handler(Display*, XErrorEvent* err) {
    if (err && err->error_code == BadAccess) {
        g_grab_error_occurred = true;
    }
    return 0;
}

bool parse_combo(Display* dpy, const std::string& combo, KeyCode& out_code, unsigned int& out_mods) {
    out_mods = 0;
    std::string key_token;
    std::stringstream ss(combo);
    std::string part;

    while (std::getline(ss, part, '+')) {
        std::string lower = part;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lower == "control" || lower == "ctrl") {
            out_mods |= ControlMask;
        } else if (lower == "alt" || lower == "mod1") {
            out_mods |= Mod1Mask;
        } else if (lower == "shift") {
            out_mods |= ShiftMask;
        } else if (lower == "super" || lower == "mod4") {
            out_mods |= Mod4Mask;
        } else {
            key_token = part;
        }
    }

    if (key_token.empty()) {
        return false;
    }
    KeySym sym = XStringToKeysym(key_token.c_str());
    if (sym == NoSymbol && key_token.size() == 1) {
        const char ch[2] = {static_cast<char>(std::tolower(static_cast<unsigned char>(key_token[0]))), '\0'};
        sym = XStringToKeysym(ch);
    }
    if (sym == NoSymbol) {
        return false;
    }
    out_code = XKeysymToKeycode(dpy, sym);
    return out_code != 0;
}

bool xtest_available(Display* dpy) {
    int ev = 0;
    int err = 0;
    int maj = 0;
    int min = 0;
    return XTestQueryExtension(dpy, &ev, &err, &maj, &min);
}

}  // namespace

GlobalHotkeys::~GlobalHotkeys() {
    ungrab_all();
}

void GlobalHotkeys::register_from_config(Display* dpy, const HotkeyConfig& cfg, ActionCallback cb) {
    ungrab_all();
    dpy_ = dpy;
    callback_ = std::move(cb);
    if (!dpy_) {
        return;
    }

    // Only modifier-based hotkeys are grabbed globally so plain keys like "E" never hijack typing.
    try_grab(HotkeyAction::TOGGLE_OVERLAY, cfg.toggle_overlay);
    try_grab(HotkeyAction::TOOL_PEN, cfg.tool_pen);
    try_grab(HotkeyAction::TOOL_HIGHLIGHTER, cfg.tool_highlighter);
    try_grab(HotkeyAction::TOOL_LASER, cfg.tool_laser);
    try_grab(HotkeyAction::TOOL_ERASER, cfg.tool_eraser);
    try_grab(HotkeyAction::UNDO, cfg.undo);
    try_grab(HotkeyAction::REDO, cfg.redo);
    try_grab(HotkeyAction::TIMER_TOGGLE_START_PAUSE, cfg.timer_toggle_start_pause);
    try_grab(HotkeyAction::TIMER_RESET, cfg.timer_reset);
    XFlush(dpy_);
}

void GlobalHotkeys::try_grab(HotkeyAction action, const std::string& combo) {
    KeyCode code = 0;
    unsigned int mods = 0;
    if (!parse_combo(dpy_, combo, code, mods) || mods == 0) {
        return;
    }

    const Window root = DefaultRootWindow(dpy_);
    const unsigned int lock_masks[4] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};

    g_grab_error_occurred = false;
    int (*prev_handler)(Display*, XErrorEvent*) = XSetErrorHandler(grab_error_handler);

    for (unsigned int lm : lock_masks) {
        XGrabKey(dpy_, code, mods | lm, root, False, GrabModeAsync, GrabModeAsync);
    }
    XSync(dpy_, False);
    XSetErrorHandler(prev_handler);

    if (!g_grab_error_occurred) {
        global_bindings_.push_back(BoundHotkey{action, code, mods});
    }
}

void GlobalHotkeys::ungrab_all() {
    if (!dpy_) {
        global_bindings_.clear();
        return;
    }
    const Window root = DefaultRootWindow(dpy_);
    const unsigned int lock_masks[4] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
    for (const auto& b : global_bindings_) {
        for (unsigned int lm : lock_masks) {
            XUngrabKey(dpy_, b.keycode, b.modifiers | lm, root);
        }
    }
    global_bindings_.clear();
    XFlush(dpy_);
}

bool GlobalHotkeys::handle_key_event(const XKeyEvent& key_ev) const {
    const unsigned int clean_state = key_ev.state & (ControlMask | Mod1Mask | ShiftMask | Mod4Mask);
    for (const auto& b : global_bindings_) {
        if (b.keycode == key_ev.keycode && b.modifiers == clean_state) {
            if (callback_) {
                callback_(b.action);
            }
            return true;
        }
    }
    return false;
}

bool GlobalHotkeys::send_key_xtest(Display* dpy, KeySym keysym) {
    if (!dpy || !xtest_available(dpy)) {
        return false;
    }
    const KeyCode code = XKeysymToKeycode(dpy, keysym);
    if (code == 0) {
        return false;
    }
    XTestFakeKeyEvent(dpy, code, True, CurrentTime);
    XTestFakeKeyEvent(dpy, code, False, CurrentTime);
    XFlush(dpy);
    return true;
}

bool GlobalHotkeys::send_combo_xtest(Display* dpy, const std::string& combo) {
    if (!dpy || !xtest_available(dpy)) {
        return false;
    }

    KeyCode key_code = 0;
    unsigned int mods = 0;
    if (!parse_combo(dpy, combo, key_code, mods) || key_code == 0) {
        return false;
    }

    struct ModifierKey {
        unsigned int mask;
        KeySym keysym;
    };
    constexpr ModifierKey kModifiers[] = {
        {ControlMask, XK_Control_L},
        {ShiftMask, XK_Shift_L},
        {Mod1Mask, XK_Alt_L},
        {Mod4Mask, XK_Super_L},
    };

    // Resolve every keycode before emitting events so a partial shortcut is
    // never sent if one modifier is missing from the active keymap.
    std::vector<KeyCode> pressed;
    for (const auto& mod : kModifiers) {
        if ((mods & mod.mask) == 0) {
            continue;
        }
        const KeyCode code = XKeysymToKeycode(dpy, mod.keysym);
        if (code == 0) {
            return false;
        }
        pressed.push_back(code);
    }

    for (const KeyCode code : pressed) {
        XTestFakeKeyEvent(dpy, code, True, CurrentTime);
    }
    XTestFakeKeyEvent(dpy, key_code, True, CurrentTime);
    XTestFakeKeyEvent(dpy, key_code, False, CurrentTime);
    for (auto it = pressed.rbegin(); it != pressed.rend(); ++it) {
        XTestFakeKeyEvent(dpy, *it, False, CurrentTime);
    }
    XFlush(dpy);
    return true;
}

}  // namespace mint_ink
