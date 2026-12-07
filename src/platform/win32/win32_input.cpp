#include "platform/win32/win32_input.hpp"

#include <algorithm>
#include <windowsx.h>

namespace mint_ink {

bool Win32InputHandler::init(HWND canvas_win, Callback cb) {
    if (!canvas_win || !IsWindow(canvas_win) || !cb) {
        return false;
    }
    canvas_win_ = canvas_win;
    callback_ = std::move(cb);
    refresh_devices();
    return true;
}

void Win32InputHandler::refresh_devices() {
    pointer_active_ = false;
}

double Win32InputHandler::query_pen_pressure(UINT32 pointer_id) const {
    POINTER_INPUT_TYPE ptr_type = PT_POINTER;
    if (!GetPointerType(pointer_id, &ptr_type)) {
        return 1.0;
    }

    if (ptr_type == PT_PEN) {
        POINTER_PEN_INFO pen_info{};
        if (GetPointerPenInfo(pointer_id, &pen_info)) {
            if ((pen_info.penMask & PEN_MASK_PRESSURE) != 0) {
                // La API de Windows Pen normaliza la presión entre 0 y 1024
                return std::clamp(static_cast<double>(pen_info.pressure) / 1024.0, 0.0, 1.0);
            }
        }
    }
    return 1.0;
}

bool Win32InputHandler::handle_message(
    HWND hwnd,
    UINT msg,
    WPARAM wparam,
    LPARAM lparam,
    LRESULT& result_out) {
    if (!callback_ || hwnd != canvas_win_) {
        return false;
    }

    switch (msg) {
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP: {
            const UINT32 pointer_id = GET_POINTERID_WPARAM(wparam);
            POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ScreenToClient(hwnd, &pt);

            PointerInputEvent ev;
            ev.x = static_cast<double>(pt.x);
            ev.y = static_cast<double>(pt.y);
            ev.pressure = (msg == WM_POINTERUP) ? 0.0 : query_pen_pressure(pointer_id);
            ev.timestamp_ms = static_cast<int64_t>(GetMessageTime());
            // ev.button = IS_POINTER_SECOND_WPARAM(wparam) ? 3 : 1;
            ev.button = ((wparam & POINTER_MESSAGE_FLAG_SECONDBUTTON) != 0) ? 3 : 1;

            if (msg == WM_POINTERDOWN) {
                pointer_active_ = true;
                SetCapture(hwnd);
                ev.type = PointerEventType::DOWN;
            } else if (msg == WM_POINTERUPDATE) {
                ev.type = PointerEventType::MOVE;
            } else {
                pointer_active_ = false;
                ReleaseCapture();
                ev.type = PointerEventType::UP;
            }

            callback_(ev);
            result_out = 0;
            return true;
        }

        case WM_POINTERCAPTURECHANGED: {
            if (!pointer_active_) {
                return false;
            }
            pointer_active_ = false;
            PointerInputEvent ev;
            ev.type = PointerEventType::DEVICE_RESET;
            ev.timestamp_ms = static_cast<int64_t>(GetMessageTime());
            callback_(ev);
            result_out = 0;
            return true;
        }

        // Si otra ventana (p. ej. la barra de herramientas) toma la captura,
        // hay que soltar el estado del trazo para no bloquear clics futuros.
        case WM_CAPTURECHANGED: {
            if (!pointer_active_) {
                return false;
            }
            pointer_active_ = false;
            PointerInputEvent ev;
            ev.type = PointerEventType::DEVICE_RESET;
            ev.timestamp_ms = static_cast<int64_t>(GetMessageTime());
            callback_(ev);
            return false;
        }

        // Respaldo para ratón estándar cuando no llegan mensajes WM_POINTER*
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            if (pointer_active_) return false;
            SetCapture(hwnd);
            PointerInputEvent ev;
            ev.type = PointerEventType::DOWN;
            ev.x = static_cast<double>(GET_X_LPARAM(lparam));
            ev.y = static_cast<double>(GET_Y_LPARAM(lparam));
            ev.pressure = 1.0;
            ev.timestamp_ms = static_cast<int64_t>(GetMessageTime());
            ev.button = (msg == WM_RBUTTONDOWN) ? 3 : 1;
            callback_(ev);
            result_out = 0;
            return true;
        }

        case WM_MOUSEMOVE: {
            if (pointer_active_) return false;
            PointerInputEvent ev;
            ev.type = PointerEventType::MOVE;
            ev.x = static_cast<double>(GET_X_LPARAM(lparam));
            ev.y = static_cast<double>(GET_Y_LPARAM(lparam));
            ev.pressure = 1.0;
            ev.timestamp_ms = static_cast<int64_t>(GetMessageTime());
            ev.button = (wparam & MK_RBUTTON) ? 3 : 1;
            callback_(ev);
            result_out = 0;
            return true;
        }

        case WM_LBUTTONUP:
        case WM_RBUTTONUP: {
            if (pointer_active_) return false;
            ReleaseCapture();
            PointerInputEvent ev;
            ev.type = PointerEventType::UP;
            ev.x = static_cast<double>(GET_X_LPARAM(lparam));
            ev.y = static_cast<double>(GET_Y_LPARAM(lparam));
            ev.pressure = 0.0;
            ev.timestamp_ms = static_cast<int64_t>(GetMessageTime());
            ev.button = (msg == WM_RBUTTONUP) ? 3 : 1;
            callback_(ev);
            result_out = 0;
            return true;
        }

        default:
            return false;
    }
}

}  // namespace mint_ink
