#pragma once

#include "platform/win32/win32_types.hpp"

#include <cstdint>
#include <functional>

namespace mint_ink {

enum class PointerEventType {
    DOWN,
    MOVE,
    UP,
    DEVICE_RESET
};

struct PointerInputEvent {
    PointerEventType type{PointerEventType::MOVE};
    double x{0.0};
    double y{0.0};
    double pressure{1.0};
    int64_t timestamp_ms{0};
    int button{1};
};

/**
 * @brief Captures Win32 Pointer/Pen pressure and mouse events on the canvas window.
 */
class Win32InputHandler {
public:
    using Callback = std::function<void(const PointerInputEvent&)>;

    bool init(HWND canvas_win, Callback cb);
    void refresh_devices();

    /**
     * @brief Processes Win32 pointer/mouse messages; returns true if handled.
     */
    bool handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, LRESULT& result_out);

private:
    HWND canvas_win_{nullptr};
    Callback callback_;
    bool pointer_active_{false};

    [[nodiscard]] double query_pen_pressure(UINT32 pointer_id) const;
};

}  // namespace mint_ink