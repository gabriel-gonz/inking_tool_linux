#include "core/canvas_state.hpp"
#include "core/eraser.hpp"

#include <algorithm>

namespace mint_ink {

CanvasState::CanvasState(const AppConfig& cfg)
    : selected_color_(cfg.tools.palette.empty() ? "#FF0000" : cfg.tools.palette.front()),
      pen_width_px_(cfg.tools.pen_width_px),
      highlighter_width_px_(cfg.tools.highlighter_width_px),
      highlighter_opacity_(cfg.tools.highlighter_opacity),
      pressure_sensitivity_(cfg.tools.pressure_sensitivity) {}

void CanvasState::set_active_monitor_id(std::string monitor_id) {
    active_monitor_id_ = std::move(monitor_id);
}

void CanvasState::set_tool(ToolType tool) {
    if (active_stroke_.has_value()) {
        (void)end_stroke();
    }
    active_tool_ = tool;
    if (tool != ToolType::CURSOR_HIGHLIGHT) {
        cursor_position_.reset();
    }
    if (tool == ToolType::PASSTHROUGH) {
        backdrop_mode_ = BackdropMode::TRANSPARENT;
        laser_points_.clear();
    }
}

void CanvasState::set_backdrop(BackdropMode mode) {
    backdrop_mode_ = mode;
    if (mode != BackdropMode::TRANSPARENT && active_tool_ == ToolType::PASSTHROUGH) {
        active_tool_ = ToolType::PEN;
    }
}

bool CanvasState::set_color(std::string_view hex_color) {
    if (!is_valid_hex_color(hex_color)) {
        return false;
    }
    selected_color_ = std::string(hex_color);
    return true;
}

void CanvasState::set_pen_width(double width_px) {
    pen_width_px_ = std::clamp(width_px, 1.0, 30.0);
}

void CanvasState::set_highlighter_width(double width_px) {
    highlighter_width_px_ = std::clamp(width_px, 5.0, 60.0);
}

bool CanvasState::begin_stroke(double x, double y, double pressure, int64_t timestamp_ms) {
    if (active_tool_ != ToolType::PEN && active_tool_ != ToolType::HIGHLIGHTER) {
        return false;
    }
    VectorStroke stroke{};
    stroke.id = "stroke-" + std::to_string(next_stroke_seq_++);
    stroke.tool = active_tool_;
    stroke.color_hex = selected_color_;
    stroke.opacity = (active_tool_ == ToolType::HIGHLIGHTER) ? highlighter_opacity_ : 1.0;
    stroke.base_width_px = (active_tool_ == ToolType::HIGHLIGHTER) ? highlighter_width_px_ : pen_width_px_;
    const double clamped_p = pressure_sensitivity_ ? std::clamp(pressure, 0.05, 1.0) : 1.0;
    stroke.points.push_back(StrokePoint{x, y, clamped_p, timestamp_ms});
    stroke.bounding_box = BoundingBox{x, y, x, y};
    active_stroke_ = std::move(stroke);
    return true;
}

bool CanvasState::append_stroke_point(double x, double y, double pressure, int64_t timestamp_ms) {
    if (!active_stroke_.has_value()) {
        return false;
    }
    if (active_stroke_->points.size() >= kMaxPointsPerStroke) {
        // Hard anti-DoS cap: close current stroke cleanly instead of unbounded growth.
        return end_stroke();
    }
    const double clamped_p = pressure_sensitivity_ ? std::clamp(pressure, 0.05, 1.0) : 1.0;
    active_stroke_->points.push_back(StrokePoint{x, y, clamped_p, timestamp_ms});
    auto& bb = active_stroke_->bounding_box;
    bb.min_x = std::min(bb.min_x, x);
    bb.min_y = std::min(bb.min_y, y);
    bb.max_x = std::max(bb.max_x, x);
    bb.max_y = std::max(bb.max_y, y);
    return true;
}

bool CanvasState::end_stroke() {
    if (!active_stroke_.has_value()) {
        return false;
    }
    VectorStroke completed = std::move(*active_stroke_);
    active_stroke_.reset();
    if (completed.points.empty()) {
        return false;
    }

    if (strokes_.size() >= kMaxUndoStrokes) {
        strokes_.erase(strokes_.begin());
    }
    strokes_.push_back(completed);

    push_undo_action(HistoryAction{HistoryAction::Kind::ADD_STROKE, {std::move(completed)}});
    redo_stack_.clear();
    return true;
}

void CanvasState::cancel_active_stroke() {
    active_stroke_.reset();
}

bool CanvasState::set_cursor_position(std::optional<CursorPosition> position) {
    if (active_tool_ != ToolType::CURSOR_HIGHLIGHT) {
        position.reset();
    }
    if (cursor_position_ == position) {
        return false;
    }
    cursor_position_ = position;
    return true;
}

void CanvasState::add_laser_point(double x, double y, int64_t timestamp_ms) {
    constexpr std::size_t kMaxLaserBuffer = 512;
    if (laser_points_.size() >= kMaxLaserBuffer) {
        laser_points_.erase(laser_points_.begin());
    }
    laser_points_.push_back(LaserPoint{x, y, timestamp_ms});
    prune_laser_points(timestamp_ms);
}

void CanvasState::prune_laser_points(int64_t now_ms) {
    std::erase_if(laser_points_, [now_ms](const LaserPoint& pt) {
        return (now_ms - pt.timestamp_ms) > kLaserDecayMs;
    });
}

std::size_t CanvasState::erase_strokes_along_segment(double x1, double y1, double x2, double y2) {
    last_erase_bounding_box_ = BoundingBox{0.0, 0.0, 0.0, 0.0};
    auto matched_indices = find_intersected_stroke_indices(strokes_, x1, y1, x2, y2, kEraserHitDistancePx);
    if (matched_indices.empty()) {
        return 0;
    }

    std::vector<VectorStroke> erased;
    erased.reserve(matched_indices.size());
    for (std::size_t idx : matched_indices) {
        erased.push_back(strokes_[idx]);
    }

    // Los trazos se eliminan completos, así que la zona a repintar es la unión
    // de sus cajas, no sólo el tramo recorrido por el borrador.
    BoundingBox erased_box = erased.front().bounding_box;
    for (std::size_t i = 1; i < erased.size(); ++i) {
        const auto& bb = erased[i].bounding_box;
        erased_box.min_x = std::min(erased_box.min_x, bb.min_x);
        erased_box.min_y = std::min(erased_box.min_y, bb.min_y);
        erased_box.max_x = std::max(erased_box.max_x, bb.max_x);
        erased_box.max_y = std::max(erased_box.max_y, bb.max_y);
    }
    last_erase_bounding_box_ = erased_box;

    remove_strokes_by_ids(erased);
    push_undo_action(HistoryAction{HistoryAction::Kind::ERASE_STROKES, std::move(erased)});
    redo_stack_.clear();
    return matched_indices.size();
}

bool CanvasState::clear_canvas() {
    if (strokes_.empty()) {
        return false;
    }
    HistoryAction action{HistoryAction::Kind::CLEAR_CANVAS, strokes_};
    strokes_.clear();
    push_undo_action(std::move(action));
    redo_stack_.clear();
    return true;
}

void CanvasState::replace_strokes(std::vector<VectorStroke> strokes) {
    active_stroke_.reset();
    strokes_ = std::move(strokes);
    undo_stack_.clear();
    redo_stack_.clear();
}

bool CanvasState::undo() {
    if (undo_stack_.empty()) {
        return false;
    }
    HistoryAction action = std::move(undo_stack_.back());
    undo_stack_.pop_back();

    switch (action.kind) {
        case HistoryAction::Kind::ADD_STROKE:
            remove_strokes_by_ids(action.strokes);
            break;
        case HistoryAction::Kind::ERASE_STROKES:
        case HistoryAction::Kind::CLEAR_CANVAS:
            for (const auto& s : action.strokes) {
                if (strokes_.size() >= kMaxUndoStrokes) {
                    strokes_.erase(strokes_.begin());
                }
                strokes_.push_back(s);
            }
            break;
    }

    redo_stack_.push_back(std::move(action));
    return true;
}

bool CanvasState::redo() {
    if (redo_stack_.empty()) {
        return false;
    }
    HistoryAction action = std::move(redo_stack_.back());
    redo_stack_.pop_back();

    switch (action.kind) {
        case HistoryAction::Kind::ADD_STROKE:
            for (const auto& s : action.strokes) {
                if (strokes_.size() >= kMaxUndoStrokes) {
                    strokes_.erase(strokes_.begin());
                }
                strokes_.push_back(s);
            }
            break;
        case HistoryAction::Kind::ERASE_STROKES:
            remove_strokes_by_ids(action.strokes);
            break;
        case HistoryAction::Kind::CLEAR_CANVAS:
            strokes_.clear();
            break;
    }

    push_undo_action(std::move(action));
    return true;
}

void CanvasState::scale_strokes(double sx, double sy) {
    if (sx <= 0.0 || sy <= 0.0) {
        return;
    }
    auto scale_vec = [sx, sy](std::vector<VectorStroke>& list) {
        for (auto& stroke : list) {
            for (auto& pt : stroke.points) {
                pt.x *= sx;
                pt.y *= sy;
            }
            recompute_bounding_box(stroke);
        }
    };
    scale_vec(strokes_);
    for (auto& act : undo_stack_) {
        scale_vec(act.strokes);
    }
    for (auto& act : redo_stack_) {
        scale_vec(act.strokes);
    }
}

void CanvasState::push_undo_action(HistoryAction action) {
    if (undo_stack_.size() >= kMaxUndoStrokes) {
        undo_stack_.erase(undo_stack_.begin());
    }
    undo_stack_.push_back(std::move(action));
}

void CanvasState::remove_strokes_by_ids(const std::vector<VectorStroke>& targets) {
    std::erase_if(strokes_, [&targets](const VectorStroke& candidate) {
        return std::any_of(targets.begin(), targets.end(), [&candidate](const VectorStroke& t) {
            return t.id == candidate.id;
        });
    });
}

void CanvasState::recompute_bounding_box(VectorStroke& stroke) {
    if (stroke.points.empty()) {
        stroke.bounding_box = {};
        return;
    }
    BoundingBox bb{
        stroke.points.front().x, stroke.points.front().y,
        stroke.points.front().x, stroke.points.front().y
    };
    for (const auto& pt : stroke.points) {
        bb.min_x = std::min(bb.min_x, pt.x);
        bb.min_y = std::min(bb.min_y, pt.y);
        bb.max_x = std::max(bb.max_x, pt.x);
        bb.max_y = std::max(bb.max_y, pt.y);
    }
    stroke.bounding_box = bb;
}

}  // namespace mint_ink
