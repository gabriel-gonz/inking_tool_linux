#include "platform/win32/win32_session.hpp"

#include <cstring>
#include <dwmapi.h>
#include <windowsx.h>
#include <cstdint>

namespace mint_ink {

namespace {
constexpr wchar_t kCanvasWindowClass[] = L"MintInkOverlayCanvasClass";
}  // namespace

Win32OverlaySession::~Win32OverlaySession() {
    shutdown();
}

bool Win32OverlaySession::init(const MonitorRect& initial_monitor, std::string* error_out) {
    shutdown();

    hinstance_ = GetModuleHandleW(nullptr);
    current_monitor_ = initial_monitor;
    refresh_compositor_state();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Win32OverlaySession::wnd_proc;
    wc.hInstance = hinstance_;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_CROSS));
    wc.lpszClassName = kCanvasWindowClass;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        if (error_out) {
            *error_out = "Failed to register Win32 overlay window class.";
        }
        return false;
    }
    class_registered_ = true;

    const DWORD ex_style = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    const DWORD style = WS_POPUP;

    canvas_win_ = CreateWindowExW(
        ex_style,
        kCanvasWindowClass,
        L"MintInkOverlay",
        style,
        initial_monitor.x,
        initial_monitor.y,
        initial_monitor.width,
        initial_monitor.height,
        nullptr,
        nullptr,
        hinstance_,
        this
    );

    if (!canvas_win_) {
        if (error_out) {
            *error_out = "Failed to create Win32 overlay HWND.";
        }
        return false;
    }

    // Habilita transparencia por píxel mediante DWM
    const MARGINS margins = {-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(canvas_win_, &margins);

    ShowWindow(canvas_win_, SW_SHOWNOACTIVATE);
    set_interactive(false, nullptr);
    raise_window();

    return true;
}

void Win32OverlaySession::shutdown() {
    if (canvas_win_) {
        DestroyWindow(canvas_win_);
        canvas_win_ = nullptr;
    }
    if (class_registered_ && hinstance_) {
        UnregisterClassW(kCanvasWindowClass, hinstance_);
        class_registered_ = false;
    }
}

void Win32OverlaySession::set_interactive(bool interactive, const MonitorRect* toolbar_hole) {
    interactive_ = interactive;
    has_input_hole_ = toolbar_hole != nullptr && toolbar_hole->width > 0 && toolbar_hole->height > 0;
    if (has_input_hole_) {
        input_hole_ = *toolbar_hole;
    }

    if (!canvas_win_) {
        return;
    }

    LONG_PTR ex_style = GetWindowLongPtrW(canvas_win_, GWL_EXSTYLE);
    if (interactive_) {
        // Captura todos los eventos de puntero/lápiz sobre el canvas.
        ex_style &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    } else {
        // Puntero normal: el overlay debe dejar pasar los clics a las demás
        // aplicaciones. Sin WS_EX_TRANSPARENT la ventana consume todo el ratón.
        ex_style |= static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    }
    SetWindowLongPtrW(canvas_win_, GWL_EXSTYLE, ex_style);

    // Reaplica el estilo para refrescar el hit-testing sin alterar el orden Z:
    // la barra de herramientas se eleva por separado y debe quedar encima.
    SetWindowPos(canvas_win_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void Win32OverlaySession::reposition(const MonitorRect& monitor) {
    current_monitor_ = monitor;
    if (!canvas_win_) {
        return;
    }
    SetWindowPos(
        canvas_win_,
        nullptr,
        monitor.x,
        monitor.y,
        monitor.width,
        monitor.height,
        SWP_NOACTIVATE | SWP_NOZORDER
    );
}

bool Win32OverlaySession::query_pointer(int& x, int& y) const {
    POINT pt{};
    if (!GetCursorPos(&pt)) {
        return false;
    }
    x = static_cast<int>(pt.x);
    y = static_cast<int>(pt.y);
    return true;
}

void Win32OverlaySession::raise_window() {
    if (!canvas_win_) {
        return;
    }
    SetWindowPos(
        canvas_win_,
        HWND_TOPMOST,
        0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW
    );
}

void Win32OverlaySession::raise_external_window(HWND win) {
    if (win && IsWindow(win)) {
        SetWindowPos(win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

MonitorRect Win32OverlaySession::window_root_rect(HWND win) const {
    MonitorRect r;
    RECT rc{};
    if (win && IsWindow(win) && GetWindowRect(win, &rc)) {
        r.x = static_cast<int>(rc.left);
        r.y = static_cast<int>(rc.top);
        r.width = static_cast<int>(rc.right - rc.left);
        r.height = static_cast<int>(rc.bottom - rc.top);
    }
    return r;
}

bool Win32OverlaySession::check_compositor_active() const {
    BOOL enabled = FALSE;
    if (SUCCEEDED(DwmIsCompositionEnabled(&enabled))) {
        return enabled == TRUE;
    }
    return true;
}

void Win32OverlaySession::refresh_compositor_state() {
    compositor_active_ = check_compositor_active();
}

cairo_surface_t* Win32OverlaySession::capture_root_rect(const MonitorRect& rect) const {
    if (rect.width <= 0 || rect.height <= 0) {
        return nullptr;
    }

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, rect.width, rect.height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = rect.width;
    bmi.bmiHeader.biHeight = -rect.height;  // Top-down DIB para coincidir con Cairo
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dib_bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
    if (dib && dib_bits) {
        HGDIOBJ old_obj = SelectObject(mem_dc, dib);
        BitBlt(mem_dc, 0, 0, rect.width, rect.height, screen_dc, rect.x, rect.y, SRCCOPY);
        SelectObject(mem_dc, old_obj);

        cairo_surface_flush(surface);
        unsigned char* dst = cairo_image_surface_get_data(surface);
        const int stride = cairo_image_surface_get_stride(surface);
        const auto* src = static_cast<const unsigned char*>(dib_bits);

        for (int y = 0; y < rect.height; ++y) {
            std::memcpy(dst + y * stride, src + y * rect.width * 4, static_cast<size_t>(rect.width * 4));
            // Asegurar canal alfa opaco (0xFF) en los píxeles capturados
            auto* row = reinterpret_cast<uint32_t*>(dst + y * stride);
            for (int x = 0; x < rect.width; ++x) {
                row[x] |= 0xFF000000U;
            }
        }
        cairo_surface_mark_dirty(surface);
    }

    if (dib) {
        DeleteObject(dib);
    }
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);

    return surface;
}

LRESULT CALLBACK Win32OverlaySession::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    Win32OverlaySession* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<Win32OverlaySession*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Win32OverlaySession*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handle_message(hwnd, msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT Win32OverlaySession::handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCHITTEST) {
        // Puntero normal: toda la ventana es transparente a los clics.
        if (!interactive_) {
            return HTTRANSPARENT;
        }

        // Con una herramienta activa sí capturamos el puntero, salvo sobre la
        // barra de herramientas. Devolver HTTRANSPARENT ahí permite que sus
        // botones respondan aunque el canvas haya quedado por encima (mismo
        // hilo de UI), evitando que el overlay "se coma" los clics.
        if (has_input_hole_) {
            const int screen_x = GET_X_LPARAM(lparam);
            const int screen_y = GET_Y_LPARAM(lparam);
            const bool inside_hole =
                screen_x >= input_hole_.x && screen_x < (input_hole_.x + input_hole_.width) &&
                screen_y >= input_hole_.y && screen_y < (input_hole_.y + input_hole_.height);
            if (inside_hole) {
                return HTTRANSPARENT;
            }
        }
        return HTCLIENT;
    }

    if (message_hook_) {
        LRESULT custom_result = 0;
        if (message_hook_(hwnd, msg, wparam, lparam, custom_result)) {
            return custom_result;
        }
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace mint_ink
