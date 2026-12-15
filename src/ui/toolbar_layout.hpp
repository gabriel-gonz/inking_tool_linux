#pragma once

#include "core/types.hpp"

#include <algorithm>
#include <cmath>

namespace mint_ink {

/**
 * @brief Responsive sizing and lane layout parameters for FloatingToolbar.
 */
struct ToolbarLayoutMetrics {
    int icon_px{28};
    int btn_min_px{28};
    int pad_v{4};
    int pad_h{6};
    int spacing{3};
    int border_width{4};
    int border_radius{8};
    int btn_radius{5};
    int btn_font_px{20};
    int timer_font_px{13};
    int timer_pad_v{3};
    int timer_pad_h{8};
    int timer_spacing{2};
    int grip_pad_v{4};
    int grip_pad_h{6};
    int lanes{1};

    bool operator==(const ToolbarLayoutMetrics& other) const = default;
    bool operator!=(const ToolbarLayoutMetrics& other) const = default;
};

namespace detail {

inline ToolbarLayoutMetrics metrics_for_scale(double s, int lanes) {
    ToolbarLayoutMetrics m;
    m.icon_px = std::clamp(static_cast<int>(std::lround(28.0 * s)), 14, 36);
    m.btn_min_px = m.icon_px;
    m.pad_v = std::max(1, static_cast<int>(std::lround(4.0 * s)));
    m.pad_h = std::max(2, static_cast<int>(std::lround(6.0 * s)));
    m.spacing = std::max(1, static_cast<int>(std::lround(3.0 * s)));
    m.border_width = std::max(2, static_cast<int>(std::lround(4.0 * s)));
    m.border_radius = std::max(4, static_cast<int>(std::lround(8.0 * s)));
    m.btn_radius = std::max(3, static_cast<int>(std::lround(5.0 * s)));
    m.btn_font_px = std::max(11, static_cast<int>(std::lround(20.0 * s)));
    m.timer_font_px = std::max(9, static_cast<int>(std::lround(13.0 * s)));
    m.timer_pad_v = std::max(1, static_cast<int>(std::lround(3.0 * s)));
    m.timer_pad_h = std::max(3, static_cast<int>(std::lround(8.0 * s)));
    m.timer_spacing = std::max(1, static_cast<int>(std::lround(2.0 * s)));
    m.grip_pad_v = std::max(1, static_cast<int>(std::lround(4.0 * s)));
    m.grip_pad_h = std::max(2, static_cast<int>(std::lround(6.0 * s)));
    m.lanes = std::max(1, lanes);
    return m;
}

inline void estimate_toolbar_size(const ToolbarLayoutMetrics& m,
                                  Orientation orientation,
                                  bool timer_visible,
                                  bool collapsed,
                                  int& out_main,
                                  int& out_cross,
                                  bool presentation_button_visible = false) {
    const int btn_w = m.icon_px + 2 * m.pad_h + 2;
    const int btn_h = m.icon_px + 2 * m.pad_v + 2;
    const int grip_w = std::max(18, static_cast<int>(std::lround(m.btn_font_px * 0.85)) + 2 * m.grip_pad_h);
    const int grip_h = std::max(18, static_cast<int>(std::lround(m.btn_font_px * 1.05)) + 2 * m.grip_pad_v);

    if (collapsed) {
        out_main = ((orientation == Orientation::HORIZONTAL) ? grip_w : grip_h) + 2 * m.border_width + 2;
        out_cross = ((orientation == Orientation::HORIZONTAL) ? grip_h : grip_w) + 2 * m.border_width + 2;
        return;
    }

    // 19 standalone buttons + opcional de presentación (solo en .pptx) + grip
    const int regular_buttons = 19 + (presentation_button_visible ? 1 : 0);
    const int timer_disp_w = static_cast<int>(std::lround(8.0 * m.timer_font_px * 0.65)) + 2 * m.timer_pad_h + 2;
    const int timer_disp_h = std::max(btn_h, static_cast<int>(std::lround(m.timer_font_px * 1.45)) + 2 * m.timer_pad_v + 2);

    const int item_main = (orientation == Orientation::HORIZONTAL) ? btn_w : btn_h;
    const int item_cross = (orientation == Orientation::HORIZONTAL) ? btn_h : btn_w;
    const int grip_main = (orientation == Orientation::HORIZONTAL) ? grip_w : grip_h;
    const int grip_cross = (orientation == Orientation::HORIZONTAL) ? grip_h : grip_w;

    const int timer_main = timer_visible
        ? (((orientation == Orientation::HORIZONTAL) ? timer_disp_w : timer_disp_h) + 2 * item_main + 2 * m.timer_spacing)
        : 0;
    const int timer_cross = timer_visible
        ? ((orientation == Orientation::HORIZONTAL) ? std::max(item_cross, timer_disp_h) : std::max(item_cross, timer_disp_w))
        : 0;

    const int top_items = 1 + regular_buttons + (timer_visible ? 1 : 0);
    const int total_items_main = grip_main + regular_buttons * item_main + timer_main;

    if (m.lanes <= 1) {
        out_main = total_items_main + (top_items - 1) * m.spacing + 2 * m.border_width + 2;
        out_cross = std::max({item_cross, grip_cross, timer_cross}) + 2 * m.border_width + 2;
    } else {
        // Items distributed across lanes; add 1 extra item_main cushion for uneven division / timer_box weight
        const int items_per_lane = (top_items + m.lanes - 1) / m.lanes;
        const int lane_main = (total_items_main + m.lanes - 1) / m.lanes + item_main / 2;
        out_main = lane_main + std::max(0, items_per_lane - 1) * m.spacing + 2 * m.border_width + 2;
        const int lane_cross = std::max({item_cross, grip_cross, timer_cross});
        out_cross = m.lanes * lane_cross + (m.lanes - 1) * m.spacing + 2 * m.border_width + 2;
    }
}

}  // namespace detail

/**
 * @brief Computes responsive toolbar metrics for the given monitor dimensions and orientation.
 */
inline ToolbarLayoutMetrics compute_toolbar_layout(int monitor_w,
                                                   int monitor_h,
                                                   Orientation orientation,
                                                   bool timer_visible,
                                                   bool collapsed,
                                                   bool presentation_button_visible = false) {
    const int safe_w = std::max(200, monitor_w);
    const int safe_h = std::max(200, monitor_h);
    const int min_dim = std::min(safe_w, safe_h);

    const double base_scale = (min_dim > 1080)
        ? std::min(1.25, 1.0 + static_cast<double>(min_dim - 1080) / 2160.0)
        : 1.0;

    if (collapsed) {
        return detail::metrics_for_scale(base_scale, 1);
    }

    const int main_dim = (orientation == Orientation::HORIZONTAL) ? safe_w : safe_h;
    const int cross_dim = (orientation == Orientation::HORIZONTAL) ? safe_h : safe_w;

    const int max_main = std::max(120, std::min(static_cast<int>(std::floor(main_dim * 0.94)), main_dim - 16));
    const int max_cross = std::max(80, std::min(static_cast<int>(std::floor(cross_dim * 0.90)), cross_dim - 16));

    // Try single lane first, scaling down from base_scale to 0.57 (~16px icons).
    for (int step = 0; step <= 40; ++step) {
        const double s = base_scale - step * 0.02;
        if (s < 0.56) {
            break;
        }
        const auto m = detail::metrics_for_scale(s, 1);
        int est_main = 0;
        int est_cross = 0;
        detail::estimate_toolbar_size(m, orientation, timer_visible, collapsed, est_main, est_cross, presentation_button_visible);
        if (est_main <= max_main && est_cross <= max_cross) {
            return m;
        }
    }

    // Fallback for very small screens: wrap into multiple lanes (rows or columns).
    for (int lanes = 2; lanes <= 4; ++lanes) {
        const double start_s = std::min(base_scale, 0.90);
        for (int step = 0; step <= 25; ++step) {
            const double s = start_s - step * 0.02;
            if (s < 0.50) {
                break;
            }
            const auto m = detail::metrics_for_scale(s, lanes);
            int est_main = 0;
            int est_cross = 0;
            detail::estimate_toolbar_size(m, orientation, timer_visible, collapsed, est_main, est_cross, presentation_button_visible);
            if (est_main <= max_main && est_cross <= max_cross) {
                return m;
            }
        }
    }

    return detail::metrics_for_scale(0.50, 3);
}

}  // namespace mint_ink
