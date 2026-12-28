#include "platform/x11/global_hotkeys.hpp"
#include "core/presentation_host.hpp"

#include <X11/extensions/XTest.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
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

Window active_window(Display* dpy) {
    Window active = None;
    const Atom net_active = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
    if (net_active != None) {
        Atom actual_type = None;
        int actual_format = 0;
        unsigned long items = 0;
        unsigned long bytes_after = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), net_active, 0, 1, False,
                               XA_WINDOW, &actual_type, &actual_format, &items,
                               &bytes_after, &data) == Success &&
            data != nullptr) {
            active = *reinterpret_cast<Window*>(data);
            XFree(data);
        }
    }

    if (active == None) {
        Window focus = None;
        int revert = 0;
        XGetInputFocus(dpy, &focus, &revert);
        if (focus != None && focus != PointerRoot) {
            active = focus;
        }
    }
    return active;
}

std::string window_title(Display* dpy, Window win) {
    std::string title;
    const Atom net_name = XInternAtom(dpy, "_NET_WM_NAME", True);
    const Atom utf8 = XInternAtom(dpy, "UTF8_STRING", True);
    if (net_name != None && utf8 != None) {
        Atom actual_type = None;
        int actual_format = 0;
        unsigned long items = 0;
        unsigned long bytes_after = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(dpy, win, net_name, 0, 1024, False, utf8, &actual_type,
                               &actual_format, &items, &bytes_after, &data) == Success &&
            data != nullptr) {
            title.assign(reinterpret_cast<const char*>(data), items);
            XFree(data);
        }
    }

    if (title.empty()) {
        char* name = nullptr;
        if (XFetchName(dpy, win, &name) && name != nullptr) {
            title = name;
            XFree(name);
        }
    }
    return title;
}

int ignore_x_error(Display*, XErrorEvent*) { return 0; }

bool is_onlyoffice_window(Display* dpy, Window win) {
    XClassHint hint{};
    if (!XGetClassHint(dpy, win, &hint)) return false;
    const std::string wm_class = std::string(hint.res_name ? hint.res_name : "") + " " +
                                 (hint.res_class ? hint.res_class : "");
    if (hint.res_name) XFree(hint.res_name);
    if (hint.res_class) XFree(hint.res_class);
    return identify_presentation_host({}, wm_class) == FocusedApp::ONLYOFFICE;
}

// Hija visible situada más arriba que ocupa al menos la mitad de `parent`. Deja
// fuera la barra de título, las pestañas ocultas y las auxiliares de 1x1.
Window main_child(Display* dpy, Window parent) {
    XWindowAttributes outer{};
    Window root = None;
    Window grandparent = None;
    Window* children = nullptr;
    unsigned int count = 0;
    if (!XGetWindowAttributes(dpy, parent, &outer) ||
        !XQueryTree(dpy, parent, &root, &grandparent, &children, &count)) {
        return None;
    }
    Window found = None;
    for (unsigned int i = count; i > 0 && found == None; --i) {
        XWindowAttributes inner{};
        if (XGetWindowAttributes(dpy, children[i - 1], &inner) &&
            inner.map_state == IsViewable &&
            2LL * inner.width * inner.height >= 1LL * outer.width * outer.height) {
            found = children[i - 1];
        }
    }
    if (children) XFree(children);
    return found;
}

// ONLYOFFICE atiende el teclado en una vista interna, pero el escritorio da el
// foco a la ventana exterior, por ejemplo al empezar la proyección. Entonces las
// teclas solo llegan si el puntero está sobre la vista, y al pulsar en la barra
// no lo está. Antes de enviar una tecla se da el foco a esa vista.
void focus_onlyoffice_view(Display* dpy) {
    auto* previous_handler = XSetErrorHandler(ignore_x_error);
    const Window active = active_window(dpy);
    if (active != None && is_onlyoffice_window(dpy, active)) {
        Window view = active;
        for (Window child = main_child(dpy, view); child != None; child = main_child(dpy, view)) {
            view = child;
        }
        Window focused = None;
        int revert_to = 0;
        XGetInputFocus(dpy, &focused, &revert_to);
        if (view != active && view != focused) {
            XSetInputFocus(dpy, view, RevertToParent, CurrentTime);
        }
    }
    XSync(dpy, False);
    XSetErrorHandler(previous_handler);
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
    try_grab(HotkeyAction::TOOL_PASSTHROUGH, cfg.tool_passthrough);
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

void GlobalHotkeys::set_escape_guard(bool active) {
    if (!dpy_ || active == (escape_guard_code_ != 0)) {
        return;
    }
    const Window root = DefaultRootWindow(dpy_);
    const unsigned int lock_masks[4] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
    const KeyCode code = active ? XKeysymToKeycode(dpy_, XK_Escape) : escape_guard_code_;
    if (code == 0) {
        return;
    }

    if (active) {
        g_grab_error_occurred = false;
        int (*prev_handler)(Display*, XErrorEvent*) = XSetErrorHandler(grab_error_handler);
        for (unsigned int lm : lock_masks) {
            XGrabKey(dpy_, code, lm, root, False, GrabModeAsync, GrabModeAsync);
        }
        XSync(dpy_, False);
        XSetErrorHandler(prev_handler);
        if (!g_grab_error_occurred) {
            escape_guard_code_ = code;
            return;
        }
    }
    for (unsigned int lm : lock_masks) {
        XUngrabKey(dpy_, code, lm, root);
    }
    XSync(dpy_, False);
    escape_guard_code_ = 0;
}

bool GlobalHotkeys::is_guarded_escape(const XKeyEvent& key_ev) const {
    return escape_guard_code_ != 0 && key_ev.keycode == escape_guard_code_ &&
           (key_ev.state & (ControlMask | Mod1Mask | ShiftMask | Mod4Mask)) == 0;
}

void GlobalHotkeys::ungrab_all() {
    set_escape_guard(false);
    // Sin atajos registrados no se toca la conexión: al salir, el destructor se
    // ejecuta cuando la sesión X11 ya la ha cerrado.
    if (!dpy_ || global_bindings_.empty()) {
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
    focus_onlyoffice_view(dpy);
    XTestFakeKeyEvent(dpy, code, True, CurrentTime);
    XTestFakeKeyEvent(dpy, code, False, CurrentTime);
    XFlush(dpy);
    return true;
}

bool GlobalHotkeys::is_key_down(Display* dpy, KeySym keysym) {
    const KeyCode code = dpy ? XKeysymToKeycode(dpy, keysym) : 0;
    if (code == 0) return false;
    char keys[32]{};
    XQueryKeymap(dpy, keys);
    return (keys[code / 8] & (1 << (code % 8))) != 0;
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

    focus_onlyoffice_view(dpy);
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

FocusedApp GlobalHotkeys::detect_focused_app(Display* dpy) {
    if (!dpy) {
        return FocusedApp::OTHER;
    }

    const Window root = DefaultRootWindow(dpy);
    Window current = active_window(dpy);
    if (current == None) {
        return FocusedApp::OTHER;
    }

    // La ventana activa puede ser un hijo; subimos hasta el toplevel que
    // declara WM_CLASS (DeckCraft y WordCraft usan ai.storyteller.*).
    std::string identity;
    Window identity_window = current;
    for (int depth = 0; depth < 8 && current != None && current != root; ++depth) {
        identity_window = current;

        XClassHint hint{};
        if (XGetClassHint(dpy, current, &hint)) {
            if (hint.res_name != nullptr) {
                identity += hint.res_name;
                identity += ' ';
                XFree(hint.res_name);
            }
            if (hint.res_class != nullptr) {
                identity += hint.res_class;
                identity += ' ';
                XFree(hint.res_class);
            }
            if (!identity.empty()) {
                break;
            }
        }

        Window query_root = None;
        Window parent = None;
        Window* children = nullptr;
        unsigned int child_count = 0;
        if (!XQueryTree(dpy, current, &query_root, &parent, &children, &child_count)) {
            break;
        }
        if (children != nullptr) {
            XFree(children);
        }
        if (parent == None || parent == current) {
            break;
        }
        current = parent;
    }

    identity += window_title(dpy, identity_window);
    return identify_focused_app(identity, {});
}

}  // namespace mint_ink
