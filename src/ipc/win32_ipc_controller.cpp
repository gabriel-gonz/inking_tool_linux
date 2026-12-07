#include "ipc/win32_ipc_controller.hpp"

#include <wtsapi32.h>

#pragma comment(lib, "Wtsapi32.lib")

namespace mint_ink {

namespace {
constexpr wchar_t kMutexName[] = L"Local\\MintInkToolbarSingleInstanceMutex";
constexpr wchar_t kRaiseMessageName[] = L"MintInkToolbar_RaiseExistingInstance";
}  // namespace

Win32IpcController::~Win32IpcController() {
    shutdown();
}

bool Win32IpcController::init_and_acquire_single_instance(DBusHandlers handlers) {
    handlers_ = std::move(handlers);
    raise_msg_id_ = RegisterWindowMessageW(kRaiseMessageName);

    instance_mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!instance_mutex_) {
        return true;
    }

    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instance_mutex_);
        instance_mutex_ = nullptr;
        return false;
    }

    return true;
}

void Win32IpcController::attach_session_notifications(HWND target_hwnd) {
    target_hwnd_ = target_hwnd;
    if (target_hwnd_ && IsWindow(target_hwnd_) && !wts_registered_) {
        if (WTSRegisterSessionNotification(target_hwnd_, NOTIFY_FOR_THIS_SESSION)) {
            wts_registered_ = true;
        }
    }
}

void Win32IpcController::shutdown() {
    if (wts_registered_ && target_hwnd_ && IsWindow(target_hwnd_)) {
        WTSUnRegisterSessionNotification(target_hwnd_);
        wts_registered_ = false;
    }
    target_hwnd_ = nullptr;

    if (instance_mutex_) {
        ReleaseMutex(instance_mutex_);
        CloseHandle(instance_mutex_);
        instance_mutex_ = nullptr;
    }
}

bool Win32IpcController::handle_window_message(UINT msg, WPARAM wparam, LPARAM /*lparam*/) {
    if (raise_msg_id_ != 0 && msg == raise_msg_id_) {
        if (handlers_.raise_toolbar) {
            handlers_.raise_toolbar();
        }
        return true;
    }

    if (msg == WM_WTSSESSION_CHANGE && wparam == WTS_SESSION_LOCK) {
        if (handlers_.on_screen_locked) {
            handlers_.on_screen_locked();
        }
        return true;
    }

    return false;
}

void Win32IpcController::emit_timer_threshold(const std::string& /*threshold_type*/, int64_t /*display_ms*/) {
    // En Windows las alertas de umbral se reflejan directamente en el HUD y la barra flotante
}

void Win32IpcController::notify_existing_instance() {
    const UINT msg_id = RegisterWindowMessageW(kRaiseMessageName);
    if (msg_id != 0) {
        PostMessageW(HWND_BROADCAST, msg_id, 0, 0);
    }
}

}  // namespace mint_ink