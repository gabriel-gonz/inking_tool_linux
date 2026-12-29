#pragma once

#include "core/types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Reversible history entry for strokes, erasures, and canvas clears.
 */
struct HistoryAction {
    enum class Kind {
        ADD_STROKE,
        ERASE_STROKES,
        CLEAR_CANVAS
    };

    Kind kind{Kind::ADD_STROKE};
    std::vector<VectorStroke> strokes;
};

/**
 * @brief Holds active ink strokes, tool/backdrop state, and bounded undo/redo history.
 */
class CanvasState {
public:
    explicit CanvasState(const AppConfig& cfg = AppConfig{});

    void set_active_monitor_id(std::string monitor_id);
    [[nodiscard]] const std::string& active_monitor_id() const noexcept { return active_monitor_id_; }

    void set_tool(ToolType tool);
    [[nodiscard]] ToolType active_tool() const noexcept { return active_tool_; }

    void set_backdrop(BackdropMode mode);
    [[nodiscard]] BackdropMode backdrop_mode() const noexcept { return backdrop_mode_; }

    [[nodiscard]] bool is_overlay_interactive() const noexcept {
        const bool click_through = active_tool_ == ToolType::PASSTHROUGH ||
                                   active_tool_ == ToolType::CURSOR_HIGHLIGHT;
        return !click_through || backdrop_mode_ != BackdropMode::TRANSPARENT;
    }

    bool set_color(std::string_view hex_color);
    [[nodiscard]] const std::string& selected_color() const noexcept { return selected_color_; }

    void set_pen_width(double width_px);
    [[nodiscard]] double pen_width() const noexcept { return pen_width_px_; }

    void set_highlighter_width(double width_px);
    [[nodiscard]] double highlighter_width() const noexcept { return highlighter_width_px_; }

    [[nodiscard]] double highlighter_opacity() const noexcept { return highlighter_opacity_; }
    [[nodiscard]] bool pressure_sensitivity() const noexcept { return pressure_sensitivity_; }

    // Stroke lifecycle
    bool begin_stroke(double x, double y, double pressure, int64_t timestamp_ms);
    bool append_stroke_point(double x, double y, double pressure, int64_t timestamp_ms);
    bool end_stroke();
    void cancel_active_stroke();

    [[nodiscard]] const std::optional<VectorStroke>& active_stroke() const noexcept {
        return active_stroke_;
    }

    // Posición del halo del resaltador de cursor (efímera). Solo se conserva con
    // CURSOR_HIGHLIGHT activo. Devuelve true si cambió y hay que repintar.
    bool set_cursor_position(std::optional<CursorPosition> position);
    [[nodiscard]] const std::optional<CursorPosition>& cursor_position() const noexcept {
        return cursor_position_;
    }

    // Laser trail (ephemeral, never enters undo history)
    void add_laser_point(double x, double y, int64_t timestamp_ms);
    void prune_laser_points(int64_t now_ms);
    [[nodiscard]] const std::vector<LaserPoint>& laser_points() const noexcept { return laser_points_; }

    // Eraser & history operations
    std::size_t erase_strokes_along_segment(double x1, double y1, double x2, double y2);
    [[nodiscard]] const BoundingBox& last_erase_bounding_box() const noexcept {
        return last_erase_bounding_box_;
    }
    bool clear_canvas();
    void replace_strokes(std::vector<VectorStroke> strokes);
    bool undo();
    bool redo();

    void scale_strokes(double sx, double sy);

    [[nodiscard]] const std::vector<VectorStroke>& strokes() const noexcept { return strokes_; }
    [[nodiscard]] std::size_t undo_depth() const noexcept { return undo_stack_.size(); }
    [[nodiscard]] std::size_t redo_depth() const noexcept { return redo_stack_.size(); }

private:
    std::string active_monitor_id_{"default"};
    ToolType active_tool_{ToolType::PASSTHROUGH};
    BackdropMode backdrop_mode_{BackdropMode::TRANSPARENT};
    std::string selected_color_{"#FF0000"};
    double pen_width_px_{4.0};
    double highlighter_width_px_{18.0};
    double highlighter_opacity_{0.35};
    bool pressure_sensitivity_{true};

    uint64_t next_stroke_seq_{1};
    std::optional<VectorStroke> active_stroke_;
    std::vector<VectorStroke> strokes_;
    std::vector<HistoryAction> undo_stack_;
    std::vector<HistoryAction> redo_stack_;
    std::vector<LaserPoint> laser_points_;
    std::optional<CursorPosition> cursor_position_;
    BoundingBox last_erase_bounding_box_{};

    void push_undo_action(HistoryAction action);
    void remove_strokes_by_ids(const std::vector<VectorStroke>& targets);
    static void recompute_bounding_box(VectorStroke& stroke);
};

}  // namespace mint_ink
