#pragma once

#include "core/types.hpp"

#include "platform/win32/win32_types.hpp"

#include <functional>
#include <string>
#include <unordered_map>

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
 * @brief Registers modifier-based global hotkeys via RegisterHotKey and sends slide keys via SendInput.
 */
class GlobalHotkeys {
public:
    using ActionCallback = std::function<void(HotkeyAction)>;

    ~GlobalHotkeys();

    void register_from_config(HWND target_hwnd, const HotkeyConfig& cfg, ActionCallback cb);
    void ungrab_all();

    bool handle_hotkey_message(WPARAM wparam) const;

    // Retiene Escape para preguntar antes de que la proyección lo reciba. Hay
    // que liberarlo antes de reenviar la tecla.
    void set_escape_guard(bool active);
    [[nodiscard]] bool is_guarded_escape(WPARAM wparam) const;

    static bool send_virtual_key(WORD virtual_key);

    /**
     * @brief Sends a key combination such as "Control+M" or "Control+Return".
     *
     * Modifiers are pressed around the final key so applications receive the
     * same events as a physical shortcut.
     */
    static bool send_key_combo(const std::string& combo);

    /**
     * @brief Detects whether the foreground window belongs to DeckCraft or WordCraft.
     */
    static FocusedApp detect_focused_app();

private:
    HWND hwnd_{nullptr};
    int next_id_{100};
    static constexpr int kEscapeGuardId = 1;
    bool escape_guarded_{false};
    ActionCallback callback_;
    std::unordered_map<int, HotkeyAction> bindings_;

    void try_register(HotkeyAction action, const std::string& combo);
};

}  // namespace mint_ink