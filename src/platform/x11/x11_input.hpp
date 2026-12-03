#pragma once

#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>

#include <functional>
#include <unordered_map>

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
 * @brief Captures XInput2 pointer, touch, and tablet pressure events on the canvas window.
 */
class X11InputHandler {
public:
    using Callback = std::function<void(const PointerInputEvent&)>;

    bool init(Display* dpy, Window canvas_win, Callback cb);
    void refresh_devices();

    /**
     * @brief Processes an XGenericEventCookie if it belongs to XInput2; returns true if handled.
     */
    bool handle_event(XEvent& ev);

    [[nodiscard]] int xi_opcode() const noexcept { return xi_opcode_; }

private:
    struct PressureRange {
        int valuator_num{-1};
        double min_val{0.0};
        double max_val{1.0};
    };

    Display* dpy_{nullptr};
    Window canvas_win_{None};
    int xi_opcode_{-1};
    Atom pressure_atom_{None};
    Atom abs_pressure_atom_{None};
    Callback callback_;
    std::unordered_map<int, PressureRange> device_pressure_;

    [[nodiscard]] double extract_pressure(const XIDeviceEvent* dev_ev) const;
};

}  // namespace mint_ink
