#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <vector>

namespace mint_ink {

/**
 * @brief Minimum Euclidean distance between two 2D line segments AB and CD.
 */
[[nodiscard]] double segment_to_segment_distance(
    double ax, double ay, double bx, double by,
    double cx, double cy, double dx, double dy) noexcept;

/**
 * @brief Finds indices of strokes within threshold_px of the eraser segment (x1,y1)-(x2,y2).
 */
[[nodiscard]] std::vector<std::size_t> find_intersected_stroke_indices(
    const std::vector<VectorStroke>& strokes,
    double x1, double y1, double x2, double y2,
    double threshold_px = kEraserHitDistancePx);

}  // namespace mint_ink
