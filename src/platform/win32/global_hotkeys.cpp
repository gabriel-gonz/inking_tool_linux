#include "platform/win32/global_hotkeys.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace mint_ink {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trim(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r\n<>");
    if (first == std::string::npos) return {};
    const size_t last = s.find_last_not_of(" \t\r\n<>");
    return s.substr(first, last - first + 1);
}

UINT parse_vk(const std::string& raw_token) {
    const std::string t = to_lower(trim(raw_token));
    if (t.empty()) return 0;

    if (t.size() == 1) {
        const char c = t[0];
        if (c >= 'a' && c <= 'z') return static_cast<UINT>(std::toupper(static_cast<unsigned char>(c)));
        if (c >= '0' && c <= '9') return static_cast<UINT>(c);
    }

    if (t == "escape" || t == "esc") return VK_ESCAPE;
    if (t == "space") return VK_SPACE;
    if (t == "return" || t == "enter") return VK_RETURN;
    if (t == "tab") return VK_TAB;
    if (t == "backspace") return VK_BACK;
    if (t == "delete" || t == "del") return VK_DELETE;
    if (t == "left") return VK_LEFT;
    if (t == "right") return VK_RIGHT;
    if (t == "up") return VK_UP;
    if (t == "down") return VK_DOWN;
    if (t == "page_up" || t == "pageup" || t == "prior") return VK_PRIOR;
    if (t == "page_down" || t == "pagedown" || t == "next") return VK_NEXT;

    if (t.size() >= 2 && t[0] == 'f') {
        try {
            const int n = std::stoi(t.substr(1));
            if (n >= 1 && n <= 24) {
                return static_cast<UINT>(VK_F1 + (n - 1));
            }
        } catch (...) {
            return 0;
        }
    }
    return 0;
}

}  // namespace

GlobalHotkeys::~GlobalHotkeys() {
    ungrab_all();
}

void GlobalHotkeys::register_from_config(HWND target_hwnd, const HotkeyConfig& cfg, ActionCallback cb) {
    ungrab_all();
    hwnd_ = target_hwnd;
    callback_ = std::move(cb);

    if (!hwnd_ || !IsWindow(hwnd_)) {
        return;
    }

    try_register(HotkeyAction::TOGGLE_OVERLAY, cfg.toggle_overlay);
    try_register(HotkeyAction::TOOL_PEN, cfg.tool_pen);
    try_register(HotkeyAction::TOOL_HIGHLIGHTER, cfg.tool_highlighter);
    try_register(HotkeyAction::TOOL_LASER, cfg.tool_laser);
    try_register(HotkeyAction::TOOL_ERASER, cfg.tool_eraser);
    try_register(HotkeyAction::CLEAR_CANVAS, cfg.clear_canvas);
    try_register(HotkeyAction::UNDO, cfg.undo);
    try_register(HotkeyAction::REDO, cfg.redo);
    try_register(HotkeyAction::TIMER_TOGGLE_START_PAUSE, cfg.timer_toggle_start_pause);
    try_register(HotkeyAction::TIMER_RESET, cfg.timer_reset);
}

void GlobalHotkeys::try_register(HotkeyAction action, const std::string& combo) {
    if (combo.empty() || !hwnd_) {
        return;
    }

    UINT mods = MOD_NOREPEAT;
    std::string normalized = combo;
    for (char& c : normalized) {
        if (c == '<' || c == '>' || c == '-') c = '+';
    }

    std::stringstream ss(normalized);
    std::string part;
    std::vector<std::string> tokens;
    while (std::getline(ss, part, '+')) {
        std::string cleaned = to_lower(trim(part));
        if (!cleaned.empty()) {
            tokens.push_back(std::move(cleaned));
        }
    }

    if (tokens.empty()) {
        return;
    }

    const UINT vk = parse_vk(tokens.back());
    if (vk == 0) {
        return;
    }

    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        const auto& m = tokens[i];
        if (m == "ctrl" || m == "control") {
            mods |= MOD_CONTROL;
        } else if (m == "alt" || m == "mod1") {
            mods |= MOD_ALT;
        } else if (m == "shift") {
            mods |= MOD_SHIFT;
        } else if (m == "super" || m == "win" || m == "mod4") {
            mods |= MOD_WIN;
        }
    }

    const int id = next_id_++;
    if (RegisterHotKey(hwnd_, id, mods, vk)) {
        bindings_[id] = action;
    }
}

void GlobalHotkeys::ungrab_all() {
    if (hwnd_ && IsWindow(hwnd_)) {
        for (const auto& [id, _] : bindings_) {
            UnregisterHotKey(hwnd_, id);
        }
    }
    bindings_.clear();
}

bool GlobalHotkeys::handle_hotkey_message(WPARAM wparam) const {
    const int id = static_cast<int>(wparam);
    const auto it = bindings_.find(id);
    if (it != bindings_.end() && callback_) {
        callback_(it->second);
        return true;
    }
    return false;
}

bool GlobalHotkeys::send_virtual_key(WORD virtual_key) {
    if (virtual_key == 0) {
        return false;
    }

    // PgUp/PgDn y las teclas de navegación son teclas extendidas (prefijo E0).
    // Enviar sólo wVk puede ser ignorado por aplicaciones que traducen el
    // scancode; replicamos el evento igual que una pulsación física.
    const bool is_extended =
        virtual_key == VK_PRIOR || virtual_key == VK_NEXT ||
        virtual_key == VK_HOME || virtual_key == VK_END ||
        virtual_key == VK_INSERT || virtual_key == VK_DELETE ||
        virtual_key == VK_UP || virtual_key == VK_DOWN ||
        virtual_key == VK_LEFT || virtual_key == VK_RIGHT;

    const UINT scan_code = MapVirtualKeyW(virtual_key, MAPVK_VK_TO_VSC);

    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = virtual_key;
    inputs[0].ki.wScan = static_cast<WORD>(scan_code);
    inputs[0].ki.dwFlags = is_extended ? KEYEVENTF_EXTENDEDKEY : 0;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = virtual_key;
    inputs[1].ki.wScan = static_cast<WORD>(scan_code);
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP | (is_extended ? KEYEVENTF_EXTENDEDKEY : 0);

    return SendInput(2, inputs, sizeof(INPUT)) == 2;
}

}  // namespace mint_ink