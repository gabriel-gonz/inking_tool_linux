#include "core/timer_engine.hpp"

#include <time.h>

#include <algorithm>
#include <cstdio>

namespace mint_ink {

int64_t TimerEngine::monotonic_now_ms() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + static_cast<int64_t>(ts.tv_nsec) / 1000000;
}

TimerEngine::TimerEngine(const TimerConfig& cfg, ClockFn clock_fn)
    : clock_fn_(std::move(clock_fn)),
      mode_(cfg.default_mode),
      target_duration_ms_(static_cast<int64_t>(std::clamp<uint32_t>(cfg.default_countdown_sec, 10, 86400)) * 1000),
      warning_threshold_pct_(std::clamp<uint32_t>(cfg.warning_threshold_pct, 50, 99)),
      show_overtime_(cfg.show_overtime),
      is_visible_(cfg.visible_in_toolbar) {}

bool TimerEngine::start() {
    if (last_start_monotonic_ms_.has_value()) {
        return true;
    }
    last_start_monotonic_ms_ = clock_fn_();
    if (status_ == TimerStatus::IDLE || status_ == TimerStatus::PAUSED) {
        status_ = TimerStatus::RUNNING;
    }
    (void)tick();
    return true;
}

bool TimerEngine::pause() {
    if (!last_start_monotonic_ms_.has_value()) {
        return true;
    }
    accumulated_elapsed_ms_ = total_elapsed_ms();
    last_start_monotonic_ms_.reset();
    if (status_ == TimerStatus::RUNNING) {
        status_ = TimerStatus::PAUSED;
    }
    return true;
}

void TimerEngine::reset() {
    accumulated_elapsed_ms_ = 0;
    last_start_monotonic_ms_.reset();
    status_ = TimerStatus::IDLE;
    warning_emitted_ = false;
    expired_emitted_ = false;
}

bool TimerEngine::toggle_start_pause() {
    return is_running() ? pause() : start();
}

bool TimerEngine::configure(TimerMode mode, uint32_t duration_sec) {
    if (mode == TimerMode::COUNTDOWN && (duration_sec < 10 || duration_sec > 86400)) {
        return false;
    }
    mode_ = mode;
    if (mode == TimerMode::COUNTDOWN) {
        target_duration_ms_ = static_cast<int64_t>(duration_sec) * 1000;
    }
    reset();
    return true;
}

void TimerEngine::set_warning_threshold_pct(uint32_t pct) {
    warning_threshold_pct_ = std::clamp<uint32_t>(pct, 50, 99);
}

void TimerEngine::set_show_overtime(bool show) {
    show_overtime_ = show;
}

void TimerEngine::set_visible(bool visible) {
    is_visible_ = visible;
}

int64_t TimerEngine::total_elapsed_ms() const {
    if (!last_start_monotonic_ms_.has_value()) {
        return accumulated_elapsed_ms_;
    }
    const int64_t delta = std::max<int64_t>(0, clock_fn_() - *last_start_monotonic_ms_);
    return accumulated_elapsed_ms_ + delta;
}

TimerThresholdEvent TimerEngine::tick() {
    if (!last_start_monotonic_ms_.has_value() || mode_ != TimerMode::COUNTDOWN) {
        return TimerThresholdEvent::NONE;
    }

    const int64_t elapsed = total_elapsed_ms();
    const int64_t remaining = target_duration_ms_ - elapsed;
    const int64_t warning_at = (target_duration_ms_ * static_cast<int64_t>(warning_threshold_pct_)) / 100;

    if (remaining <= 0) {
        status_ = TimerStatus::EXPIRED_OVERTIME;
        if (!expired_emitted_) {
            expired_emitted_ = true;
            warning_emitted_ = true;
            return TimerThresholdEvent::EXPIRED;
        }
        return TimerThresholdEvent::NONE;
    }

    if (elapsed >= warning_at) {
        status_ = TimerStatus::WARNING;
        if (!warning_emitted_) {
            warning_emitted_ = true;
            return TimerThresholdEvent::WARNING;
        }
        return TimerThresholdEvent::NONE;
    }

    status_ = TimerStatus::RUNNING;
    return TimerThresholdEvent::NONE;
}

TimerSnapshot TimerEngine::snapshot() const {
    const int64_t elapsed = total_elapsed_ms();
    int64_t display = elapsed;
    if (mode_ == TimerMode::COUNTDOWN) {
        const int64_t remaining = target_duration_ms_ - elapsed;
        if (remaining <= 0 && !show_overtime_) {
            display = 0;
        } else {
            display = remaining;
        }
    }
    return TimerSnapshot{mode_, status_, display, is_running(), is_visible_};
}

std::string TimerEngine::formatted_display() const {
    const auto snap = snapshot();
    const bool negative = snap.display_ms < 0;
    const int64_t abs_sec = (negative ? -snap.display_ms : snap.display_ms) / 1000;

    const int64_t hours = abs_sec / 3600;
    const int64_t mins = (abs_sec % 3600) / 60;
    const int64_t secs = abs_sec % 60;

    char buf[32]{};
    if (hours > 0 || (mode_ == TimerMode::STOPWATCH && !negative)) {
        std::snprintf(buf, sizeof(buf), "%s%02lld:%02lld:%02lld",
                      negative ? "+" : "",
                      static_cast<long long>(hours),
                      static_cast<long long>(mins),
                      static_cast<long long>(secs));
    } else {
        std::snprintf(buf, sizeof(buf), "%s%02lld:%02lld",
                      negative ? "+" : "",
                      static_cast<long long>(mins),
                      static_cast<long long>(secs));
    }
    return std::string(buf);
}

}  // namespace mint_ink
