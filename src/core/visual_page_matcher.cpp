#include "core/visual_page_matcher.hpp"

#include <algorithm>
#include <cmath>

namespace mint_ink {

void VisualPageMatcher::clear() {
    thumbnails_.clear();
}

void VisualPageMatcher::set_thumbnails(std::vector<GrayThumbnail> thumbnails) {
    thumbnails_ = std::move(thumbnails);
}

GrayThumbnail VisualPageMatcher::downsample_bgra(
    const uint8_t* data, int src_w, int src_h, int stride_bytes,
    int dst_w, int dst_h) {
    GrayThumbnail out;
    if (!data || src_w <= 0 || src_h <= 0 || stride_bytes < src_w * 4 || dst_w <= 0 || dst_h <= 0) {
        return out;
    }

    out.width = dst_w;
    out.height = dst_h;
    out.pixels.resize(static_cast<std::size_t>(dst_w) * static_cast<std::size_t>(dst_h));

    for (int dy = 0; dy < dst_h; ++dy) {
        const int y0 = (dy * src_h) / dst_h;
        const int y1 = std::max(y0 + 1, ((dy + 1) * src_h) / dst_h);
        for (int dx = 0; dx < dst_w; ++dx) {
            const int x0 = (dx * src_w) / dst_w;
            const int x1 = std::max(x0 + 1, ((dx + 1) * src_w) / dst_w);

            uint64_t sum = 0;
            uint64_t count = 0;
            for (int y = y0; y < y1; ++y) {
                const uint8_t* row = data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride_bytes);
                for (int x = x0; x < x1; ++x) {
                    const uint8_t b = row[x * 4 + 0];
                    const uint8_t g = row[x * 4 + 1];
                    const uint8_t r = row[x * 4 + 2];
                    // BT.601 luma
                    const uint32_t luma = (299u * r + 587u * g + 114u * b) / 1000u;
                    sum += luma;
                    ++count;
                }
            }
            out.pixels[static_cast<std::size_t>(dy) * static_cast<std::size_t>(dst_w) + static_cast<std::size_t>(dx)] =
                static_cast<uint8_t>(count > 0 ? (sum / count) : 0);
        }
    }
    return out;
}

double VisualPageMatcher::compute_ncc(const GrayThumbnail& a, const GrayThumbnail& b) {
    if (!a.valid() || !b.valid() || a.width != b.width || a.height != b.height) {
        return -1.0;
    }
    const std::size_t n = a.pixels.size();
    double sum_a = 0.0;
    double sum_b = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        sum_a += a.pixels[i];
        sum_b += b.pixels[i];
    }
    const double mean_a = sum_a / static_cast<double>(n);
    const double mean_b = sum_b / static_cast<double>(n);

    double num = 0.0;
    double den_a = 0.0;
    double den_b = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double da = static_cast<double>(a.pixels[i]) - mean_a;
        const double db = static_cast<double>(b.pixels[i]) - mean_b;
        num += da * db;
        den_a += da * da;
        den_b += db * db;
    }
    const double denom = std::sqrt(den_a * den_b);
    if (denom < 1e-9) {
        // Uniform / blank frames: compare closeness of mean brightness.
        const double diff = std::abs(mean_a - mean_b) / 255.0;
        return 1.0 - diff;
    }
    return num / denom;
}

std::optional<int> VisualPageMatcher::match_page(const GrayThumbnail& capture, double min_ncc) const {
    if (!capture.valid() || thumbnails_.empty()) return std::nullopt;

    int best_page = -1;
    double best_score = min_ncc;
    for (std::size_t i = 0; i < thumbnails_.size(); ++i) {
        const double score = compute_ncc(capture, thumbnails_[i]);
        if (score >= best_score) {
            best_score = score;
            best_page = static_cast<int>(i) + 1;
        }
    }
    if (best_page > 0) return best_page;
    return std::nullopt;
}


std::optional<int> VisualPageMatcher::match_page_fullscreen(
    const uint8_t* data, int src_w, int src_h, int stride_bytes,
    double min_ncc) const {
    if (!data || src_w <= 0 || src_h <= 0 || stride_bytes < src_w * 4) {
        return std::nullopt;
    }

    double best_score = min_ncc;
    int best_page = -1;
    constexpr double aspects[] = {16.0 / 9.0, 16.0 / 10.0, 4.0 / 3.0};
    for (double aspect : aspects) {
        int crop_w = src_w;
        int crop_h = static_cast<int>(src_w / aspect + 0.5);
        if (crop_h > src_h) {
            crop_h = src_h;
            crop_w = static_cast<int>(src_h * aspect + 0.5);
        }
        const uint8_t* origin = data +
            static_cast<std::size_t>((src_h - crop_h) / 2) * stride_bytes +
            static_cast<std::size_t>((src_w - crop_w) / 2) * 4;
        const auto candidate = downsample_bgra(origin, crop_w, crop_h, stride_bytes);
        for (std::size_t i = 0; i < thumbnails_.size(); ++i) {
            const double score = compute_ncc(candidate, thumbnails_[i]);
            if (score > best_score) {
                best_score = score;
                best_page = static_cast<int>(i) + 1;
            }
        }
    }
    return best_page > 0 ? std::optional<int>(best_page) : std::nullopt;
}

std::optional<int> VisualPageMatcher::match_page_in_capture(
    const uint8_t* data, int src_w, int src_h, int stride_bytes,
    double min_ncc) const {
    if (!data || src_w <= 0 || src_h <= 0 || stride_bytes < src_w * 4 ||
        thumbnails_.empty()) {
        return std::nullopt;
    }

    // ONLYOFFICE cambia la posición y el tamaño del lienzo según la resolución,
    // el zoom y los paneles visibles. Explorar ventanas 16:9 evita fijar un ROI
    // que pueda incluir la cinta o el panel de miniaturas.
    double best_score = min_ncc;
    int best_page = -1;
    constexpr double scales[] = {0.48, 0.62, 0.76, 0.90};

    for (double scale : scales) {
        const int crop_w = static_cast<int>(src_w * scale);
        const int crop_h = static_cast<int>(crop_w * 9.0 / 16.0);
        if (crop_w < 160 || crop_h < 90 || crop_h > src_h) continue;

        const int step_x = std::max(16, crop_w / 6);
        const int step_y = std::max(16, crop_h / 6);
        for (int y = 0; y + crop_h <= src_h; y += step_y) {
            for (int x = 0; x + crop_w <= src_w; x += step_x) {
                GrayThumbnail candidate;
                candidate.width = kDefaultWidth;
                candidate.height = kDefaultHeight;
                candidate.pixels.resize(
                    static_cast<std::size_t>(kDefaultWidth) * kDefaultHeight);

                // Sample one center pixel per destination cell. This keeps the
                // multi-position search inexpensive even on high-resolution screens.
                for (int dy = 0; dy < kDefaultHeight; ++dy) {
                    const int sy = y + std::min(
                        crop_h - 1, ((2 * dy + 1) * crop_h) / (2 * kDefaultHeight));
                    const uint8_t* row = data +
                        static_cast<std::size_t>(sy) * stride_bytes;
                    for (int dx = 0; dx < kDefaultWidth; ++dx) {
                        const int sx = x + std::min(
                            crop_w - 1, ((2 * dx + 1) * crop_w) / (2 * kDefaultWidth));
                        const uint8_t* px = row + sx * 4;
                        candidate.pixels[static_cast<std::size_t>(dy) * kDefaultWidth + dx] =
                            static_cast<uint8_t>(
                                (299u * px[2] + 587u * px[1] + 114u * px[0]) / 1000u);
                    }
                }

                for (std::size_t i = 0; i < thumbnails_.size(); ++i) {
                    const double score = compute_ncc(candidate, thumbnails_[i]);
                    if (score > best_score) {
                        best_score = score;
                        best_page = static_cast<int>(i) + 1;
                    }
                }
            }
        }
    }

    return best_page > 0 ? std::optional<int>(best_page) : std::nullopt;
}

}  // namespace mint_ink
