#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace mint_ink {

enum class TimerThresholdEvent {
    NONE,
    WARNING,
    EXPIRED
};

struct TimerSnapshot {
    TimerMode mode{TimerMode::STOPWATCH};
    TimerStatus status{TimerStatus::IDLE};
    int64_t display_ms{0};
    bool is_running{false};
    bool is_visible{true};
};

/**
 * @brief Monotonic-clock presentation timer supporting Stopwatch and Countdown modes.
 */
class TimerEngine {
public:
    using ClockFn = std::function<int64_t()>;

    explicit TimerEngine(const TimerConfig& cfg = TimerConfig{}, ClockFn clock_fn = monotonic_now_ms);

    [[nodiscard]] static int64_t monotonic_now_ms();

    bool start();
    bool pause();
    void reset();
    bool toggle_start_pause();

    bool configure(TimerMode mode, uint32_t duration_sec);
    void set_warning_threshold_pct(uint32_t pct);
    void set_show_overtime(bool show);
    void set_visible(bool visible);

    [[nodiscard]] TimerThresholdEvent tick();
    [[nodiscard]] TimerSnapshot snapshot() const;
    [[nodiscard]] std::string formatted_display() const;

    [[nodiscard]] TimerMode mode() const noexcept { return mode_; }
    [[nodiscard]] TimerStatus status() const noexcept { return status_; }
    [[nodiscard]] bool is_running() const noexcept { return last_start_monotonic_ms_.has_value(); }
    [[nodiscard]] bool is_visible() const noexcept { return is_visible_; }
    [[nodiscard]] int64_t target_duration_ms() const noexcept { return target_duration_ms_; }

private:
    ClockFn clock_fn_;
    TimerMode mode_{TimerMode::STOPWATCH};
    TimerStatus status_{TimerStatus::IDLE};
    int64_t target_duration_ms_{900000};
    int64_t accumulated_elapsed_ms_{0};
    std::optional<int64_t> last_start_monotonic_ms_;
    uint32_t warning_threshold_pct_{80};
    bool show_overtime_{true};
    bool is_visible_{true};
    bool warning_emitted_{false};
    bool expired_emitted_{false};

    [[nodiscard]] int64_t total_elapsed_ms() const;
};

}  // namespace mint_ink
