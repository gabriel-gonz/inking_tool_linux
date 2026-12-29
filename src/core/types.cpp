#include "core/types.hpp"

#include <algorithm>
#include <cctype>

namespace mint_ink {

bool BoundingBox::intersects_expanded(const BoundingBox& other, double margin) const noexcept {
    return !(max_x + margin < other.min_x ||
             min_x - margin > other.max_x ||
             max_y + margin < other.min_y ||
             min_y - margin > other.max_y);
}

std::string to_string(ToolType tool) {
    switch (tool) {
        case ToolType::PASSTHROUGH: return "PASSTHROUGH";
        case ToolType::LASER: return "LASER";
        case ToolType::PEN: return "PEN";
        case ToolType::HIGHLIGHTER: return "HIGHLIGHTER";
        case ToolType::ERASER_STROKE: return "ERASER_STROKE";
        case ToolType::CURSOR_HIGHLIGHT: return "CURSOR_HIGHLIGHT";
    }
    return "PASSTHROUGH";
}

std::optional<ToolType> tool_from_string(std::string_view s) {
    if (s == "PASSTHROUGH") return ToolType::PASSTHROUGH;
    if (s == "LASER") return ToolType::LASER;
    if (s == "PEN") return ToolType::PEN;
    if (s == "HIGHLIGHTER") return ToolType::HIGHLIGHTER;
    if (s == "ERASER_STROKE") return ToolType::ERASER_STROKE;
    if (s == "CURSOR_HIGHLIGHT") return ToolType::CURSOR_HIGHLIGHT;
    return std::nullopt;
}

std::string to_string(BackdropMode mode) {
    switch (mode) {
        case BackdropMode::TRANSPARENT: return "TRANSPARENT";
        case BackdropMode::BLACK: return "BLACK";
        case BackdropMode::WHITE: return "WHITE";
    }
    return "TRANSPARENT";
}

std::optional<BackdropMode> backdrop_from_string(std::string_view s) {
    if (s == "TRANSPARENT") return BackdropMode::TRANSPARENT;
    if (s == "BLACK") return BackdropMode::BLACK;
    if (s == "WHITE") return BackdropMode::WHITE;
    return std::nullopt;
}

std::string to_string(TimerMode mode) {
    switch (mode) {
        case TimerMode::STOPWATCH: return "STOPWATCH";
        case TimerMode::COUNTDOWN: return "COUNTDOWN";
    }
    return "STOPWATCH";
}

std::optional<TimerMode> timer_mode_from_string(std::string_view s) {
    if (s == "STOPWATCH") return TimerMode::STOPWATCH;
    if (s == "COUNTDOWN") return TimerMode::COUNTDOWN;
    return std::nullopt;
}

std::string to_string(TimerStatus status) {
    switch (status) {
        case TimerStatus::IDLE: return "IDLE";
        case TimerStatus::RUNNING: return "RUNNING";
        case TimerStatus::PAUSED: return "PAUSED";
        case TimerStatus::WARNING: return "WARNING";
        case TimerStatus::EXPIRED_OVERTIME: return "EXPIRED_OVERTIME";
    }
    return "IDLE";
}

std::string to_string(Orientation orientation) {
    return orientation == Orientation::VERTICAL ? "V" : "H";
}

Orientation orientation_from_string(std::string_view s) {
    return s == "V" ? Orientation::VERTICAL : Orientation::HORIZONTAL;
}

bool is_valid_hex_color(std::string_view hex) {
    if (hex.size() != 7 || hex[0] != '#') {
        return false;
    }
    return std::all_of(hex.begin() + 1, hex.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
    });
}

}  // namespace mint_ink
