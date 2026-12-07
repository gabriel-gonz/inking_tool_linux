#include "platform/win32/win32_monitor.hpp"

#include <windows.h>

namespace mint_ink {

namespace {

std::string wide_to_utf8(const wchar_t* wide) {
    if (!wide || wide[0] == L'\0') {
        return "DISPLAY";
    }
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) {
        return "DISPLAY";
    }
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), len, nullptr, nullptr);
    return out;
}

BOOL CALLBACK enum_monitors_cb(HMONITOR hmon, HDC /*hdc*/, LPRECT /*rect*/, LPARAM data) {
    auto* list = reinterpret_cast<std::vector<MonitorRect>*>(data);
    if (!list) {
        return FALSE;
    }

    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(MONITORINFOEXW);
    if (!GetMonitorInfoW(hmon, &mi)) {
        return TRUE;
    }

    MonitorRect mr;
    mr.name = wide_to_utf8(mi.szDevice);
    mr.x = static_cast<int>(mi.rcMonitor.left);
    mr.y = static_cast<int>(mi.rcMonitor.top);
    mr.width = static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left);
    mr.height = static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top);
    mr.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

    list->push_back(std::move(mr));
    return TRUE;
}

}  // namespace

std::vector<MonitorRect> query_win32_monitors() {
    std::vector<MonitorRect> monitors;
    EnumDisplayMonitors(nullptr, nullptr, enum_monitors_cb, reinterpret_cast<LPARAM>(&monitors));

    if (monitors.empty()) {
        MonitorRect fallback;
        fallback.name = "primary";
        fallback.x = GetSystemMetrics(SM_XVIRTUALSCREEN);
        fallback.y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        fallback.width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        fallback.height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        fallback.primary = true;
        monitors.push_back(std::move(fallback));
    }

    return monitors;
}

MonitorRect monitor_containing_point(
    const std::vector<MonitorRect>& monitors,
    int cx,
    int cy) {
    for (const auto& m : monitors) {
        if (cx >= m.x && cx < (m.x + m.width) &&
            cy >= m.y && cy < (m.y + m.height)) {
            return m;
        }
    }
    for (const auto& m : monitors) {
        if (m.primary) {
            return m;
        }
    }
    if (!monitors.empty()) {
        return monitors.front();
    }
    return MonitorRect{};
}

}  // namespace mint_ink