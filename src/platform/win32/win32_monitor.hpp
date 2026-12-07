#pragma once

#include <string>
#include <vector>

namespace mint_ink {

struct MonitorRect {
    std::string name{"default"};
    int x{0};
    int y{0};
    int width{1920};
    int height{1080};
    bool primary{true};
};

/**
 * @brief Queries active Win32 display monitors (with virtual screen fallback).
 */
[[nodiscard]] std::vector<MonitorRect> query_win32_monitors();

/**
 * @brief Returns the monitor containing (cx, cy), or the primary/first monitor as fallback.
 */
[[nodiscard]] MonitorRect monitor_containing_point(
    const std::vector<MonitorRect>& monitors,
    int cx,
    int cy);

}  // namespace mint_ink