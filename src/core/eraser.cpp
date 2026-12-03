#include "core/eraser.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mint_ink {

namespace {

double point_to_segment_distance_sq(double px, double py,
                                      double ax, double ay,
                                      double bx, double by) noexcept {
    const double abx = bx - ax;
    const double aby = by - ay;
    const double len_sq = abx * abx + aby * aby;
    if (len_sq <= 1e-9) {
        const double dx = px - ax;
        const double dy = py - ay;
        return dx * dx + dy * dy;
    }
    const double t = std::clamp(((px - ax) * abx + (py - ay) * aby) / len_sq, 0.0, 1.0);
    const double proj_x = ax + t * abx;
    const double proj_y = ay + t * aby;
    const double dx = px - proj_x;
    const double dy = py - proj_y;
    return dx * dx + dy * dy;
}

double orientation_cross(double ax, double ay, double bx, double by, double cx, double cy) noexcept {
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

bool on_segment(double px, double py, double ax, double ay, double bx, double by) noexcept {
    return px >= std::min(ax, bx) - 1e-9 && px <= std::max(ax, bx) + 1e-9 &&
           py >= std::min(ay, by) - 1e-9 && py <= std::max(ay, by) + 1e-9;
}

bool segments_intersect(double ax, double ay, double bx, double by,
                        double cx, double cy, double dx, double dy) noexcept {
    const double d1 = orientation_cross(cx, cy, dx, dy, ax, ay);
    const double d2 = orientation_cross(cx, cy, dx, dy, bx, by);
    const double d3 = orientation_cross(ax, ay, bx, by, cx, cy);
    const double d4 = orientation_cross(ax, ay, bx, by, dx, dy);

    if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
        ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) {
        return true;
    }
    if (std::abs(d1) < 1e-9 && on_segment(ax, ay, cx, cy, dx, dy)) return true;
    if (std::abs(d2) < 1e-9 && on_segment(bx, by, cx, cy, dx, dy)) return true;
    if (std::abs(d3) < 1e-9 && on_segment(cx, cy, ax, ay, bx, by)) return true;
    if (std::abs(d4) < 1e-9 && on_segment(dx, dy, ax, ay, bx, by)) return true;
    return false;
}

}  // namespace

double segment_to_segment_distance(double ax, double ay, double bx, double by,
                                   double cx, double cy, double dx, double dy) noexcept {
    if (segments_intersect(ax, ay, bx, by, cx, cy, dx, dy)) {
        return 0.0;
    }
    const double d1 = point_to_segment_distance_sq(ax, ay, cx, cy, dx, dy);
    const double d2 = point_to_segment_distance_sq(bx, by, cx, cy, dx, dy);
    const double d3 = point_to_segment_distance_sq(cx, cy, ax, ay, bx, by);
    const double d4 = point_to_segment_distance_sq(dx, dy, ax, ay, bx, by);
    return std::sqrt(std::min({d1, d2, d3, d4}));
}

std::vector<std::size_t> find_intersected_stroke_indices(
    const std::vector<VectorStroke>& strokes,
    double x1, double y1, double x2, double y2,
    double threshold_px) {
    std::vector<std::size_t> hits;
    const BoundingBox eraser_box{
        std::min(x1, x2), std::min(y1, y2),
        std::max(x1, x2), std::max(y1, y2)
    };

    for (std::size_t i = 0; i < strokes.size(); ++i) {
        const auto& stroke = strokes[i];
        if (stroke.points.empty()) {
            continue;
        }
        if (!stroke.bounding_box.intersects_expanded(eraser_box, threshold_px)) {
            continue;
        }
        if (stroke.points.size() == 1) {
            const auto& p = stroke.points.front();
            if (std::sqrt(point_to_segment_distance_sq(p.x, p.y, x1, y1, x2, y2)) < threshold_px) {
                hits.push_back(i);
            }
            continue;
        }
        for (std::size_t j = 1; j < stroke.points.size(); ++j) {
            const auto& a = stroke.points[j - 1];
            const auto& b = stroke.points[j];
            if (segment_to_segment_distance(x1, y1, x2, y2, a.x, a.y, b.x, b.y) < threshold_px) {
                hits.push_back(i);
                break;
            }
        }
    }
    return hits;
}

}  // namespace mint_ink
