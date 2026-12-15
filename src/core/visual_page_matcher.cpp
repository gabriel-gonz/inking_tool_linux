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

namespace {

// Remuestrea (promediando área) una región de src al tamaño tw x th.
void resample_region(const GrayThumbnail& src, double rx, double ry, double rw, double rh,
                     int tw, int th, GrayThumbnail& out) {
    out.width = tw;
    out.height = th;
    out.pixels.assign(static_cast<std::size_t>(tw) * static_cast<std::size_t>(th), 0);
    if (!src.valid() || rw <= 0.0 || rh <= 0.0) return;

    const int sw = src.width;
    const int sh = src.height;
    for (int ty = 0; ty < th; ++ty) {
        const double sy0 = ry + (static_cast<double>(ty) * rh) / static_cast<double>(th);
        const double sy1 = ry + (static_cast<double>(ty + 1) * rh) / static_cast<double>(th);
        const int y0 = std::clamp(static_cast<int>(std::floor(sy0)), 0, sh - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(sy1)), y0 + 1, sh);
        for (int tx = 0; tx < tw; ++tx) {
            const double sx0 = rx + (static_cast<double>(tx) * rw) / static_cast<double>(tw);
            const double sx1 = rx + (static_cast<double>(tx + 1) * rw) / static_cast<double>(tw);
            const int x0 = std::clamp(static_cast<int>(std::floor(sx0)), 0, sw - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil(sx1)), x0 + 1, sw);
            uint64_t sum = 0;
            uint64_t count = 0;
            for (int y = y0; y < y1; ++y) {
                const uint8_t* row = src.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(sw);
                for (int x = x0; x < x1; ++x) {
                    sum += row[x];
                    ++count;
                }
            }
            out.pixels[static_cast<std::size_t>(ty) * static_cast<std::size_t>(tw) +
                       static_cast<std::size_t>(tx)] =
                static_cast<uint8_t>(count > 0 ? (sum / count) : 0);
        }
    }
}

struct PreparedPage {
    bool valid{false};
    double mean{0.0};
    double norm{0.0};
    std::vector<double> unit;  // vector centrado y normalizado (norma 1)
};

struct PreparedSet {
    int width{0};
    int height{0};
    std::vector<PreparedPage> pages;
};

PreparedSet prepare_pages(const std::vector<GrayThumbnail>& thumbs, int lw, int lh) {
    PreparedSet set;
    set.width = lw;
    set.height = lh;
    set.pages.resize(thumbs.size());
    const std::size_t n = static_cast<std::size_t>(lw) * static_cast<std::size_t>(lh);
    GrayThumbnail resized;
    for (std::size_t p = 0; p < thumbs.size(); ++p) {
        PreparedPage& out = set.pages[p];
        out.valid = thumbs[p].valid();
        if (!out.valid) continue;
        if (thumbs[p].width == lw && thumbs[p].height == lh) {
            resized = thumbs[p];
        } else {
            resample_region(thumbs[p], 0.0, 0.0,
                            static_cast<double>(thumbs[p].width),
                            static_cast<double>(thumbs[p].height),
                            lw, lh, resized);
        }
        double sum = 0.0;
        for (uint8_t v : resized.pixels) sum += static_cast<double>(v);
        out.mean = sum / static_cast<double>(n);
        double ss = 0.0;
        for (uint8_t v : resized.pixels) {
            const double d = static_cast<double>(v) - out.mean;
            ss += d * d;
        }
        out.norm = std::sqrt(ss);
        if (out.norm < 1e-9) {
            out.norm = 0.0;
            out.unit.clear();
        } else {
            out.unit.resize(n);
            for (std::size_t i = 0; i < n; ++i) {
                out.unit[i] = (static_cast<double>(resized.pixels[i]) - out.mean) / out.norm;
            }
        }
    }
    return set;
}

}  // namespace

std::optional<int> VisualPageMatcher::match_page_in_capture(const GrayThumbnail& capture,
                                                            double min_ncc) const {
    if (!capture.valid() || thumbnails_.empty()) return std::nullopt;
    if (!thumbnails_.front().valid()) return std::nullopt;

    // Si la captura ya tiene el tamaño exacto de las miniaturas, conservar el
    // camino directo (comportamiento previo).
    bool same_size = true;
    for (const auto& t : thumbnails_) {
        if (!t.valid() || t.width != capture.width || t.height != capture.height) {
            same_size = false;
            break;
        }
    }
    if (same_size) return match_page(capture, min_ncc);

    const int tw = thumbnails_.front().width;
    const int th = thumbnails_.front().height;
    bool all_same = true;
    for (const auto& t : thumbnails_) {
        if (!t.valid() || t.width != tw || t.height != th) {
            all_same = false;
            break;
        }
    }
    if (!all_same) return std::nullopt;

    const int cw = capture.width;
    const int ch = capture.height;
    const double aspect = static_cast<double>(tw) / static_cast<double>(th);
    double max_w = 0.0;
    double max_h = 0.0;
    if (static_cast<double>(cw) / static_cast<double>(ch) > aspect) {
        max_h = static_cast<double>(ch);
        max_w = max_h * aspect;
    } else {
        max_w = static_cast<double>(cw);
        max_h = max_w / aspect;
    }

    // Niveles de resolución: grueso -> medio -> completa.
    std::vector<std::pair<int, int>> levels;
    if (tw >= 32 && th >= 18) {
        levels.emplace_back(std::max(8, tw / 4), std::max(5, th / 4));
    }
    if (tw >= 16 && th >= 9) {
        levels.emplace_back(std::max(8, tw / 2), std::max(5, th / 2));
    }
    levels.emplace_back(tw, th);

    int best_page = -1;
    double best_score = -1.0;
    double best_scale = 1.0;
    double best_x = 0.0;
    double best_y = 0.0;
    double pos_span_x = 0.0;
    double pos_span_y = 0.0;
    double scale_span = 0.05;

    GrayThumbnail candidate;
    std::vector<double> candidate_unit;

    auto evaluate = [&](const PreparedSet& prep, double scale, double x, double y,
                        int& out_page, double& out_score) {
        const int lw = prep.width;
        const int lh = prep.height;
        const double crop_w = max_w * scale;
        const double crop_h = max_h * scale;
        const double clamped_x = std::clamp(x, 0.0, std::max(0.0, static_cast<double>(cw) - crop_w));
        const double clamped_y = std::clamp(y, 0.0, std::max(0.0, static_cast<double>(ch) - crop_h));
        resample_region(capture, clamped_x, clamped_y, crop_w, crop_h, lw, lh, candidate);

        const std::size_t n = static_cast<std::size_t>(lw) * static_cast<std::size_t>(lh);
        double sum = 0.0;
        for (uint8_t v : candidate.pixels) sum += static_cast<double>(v);
        const double mean = sum / static_cast<double>(n);
        double ss = 0.0;
        for (uint8_t v : candidate.pixels) {
            const double d = static_cast<double>(v) - mean;
            ss += d * d;
        }
        const double norm = std::sqrt(ss);
        if (norm >= 1e-9) {
            candidate_unit.resize(n);
            for (std::size_t i = 0; i < n; ++i) {
                candidate_unit[i] =
                    (static_cast<double>(candidate.pixels[i]) - mean) / norm;
            }
        } else {
            candidate_unit.clear();
        }

        out_page = -1;
        out_score = -1.0;
        for (std::size_t p = 0; p < prep.pages.size(); ++p) {
            const PreparedPage& page = prep.pages[p];
            if (!page.valid) continue;
            double score = 0.0;
            if (norm < 1e-9 || page.norm < 1e-9) {
                score = 1.0 - std::abs(mean - page.mean) / 255.0;
            } else {
                double dot = 0.0;
                for (std::size_t i = 0; i < n; ++i) {
                    dot += candidate_unit[i] * page.unit[i];
                }
                score = dot;
            }
            if (score > out_score) {
                out_score = score;
                out_page = static_cast<int>(p) + 1;
            }
        }
    };

    for (std::size_t li = 0; li < levels.size(); ++li) {
        const PreparedSet prep = prepare_pages(thumbnails_, levels[li].first, levels[li].second);
        double level_best_score = -1.0;
        int level_best_page = -1;
        double level_best_scale = best_scale;
        double level_best_x = best_x;
        double level_best_y = best_y;

        if (li == 0) {
            // Búsqueda global: escalas 1.0..0.4 y rejilla 9x9 de posiciones.
            for (int si = 0; si <= 12; ++si) {
                const double scale = 1.0 - 0.05 * static_cast<double>(si);
                const double crop_w = max_w * scale;
                const double crop_h = max_h * scale;
                const double range_x = std::max(0.0, static_cast<double>(cw) - crop_w);
                const double range_y = std::max(0.0, static_cast<double>(ch) - crop_h);
                for (int iy = 0; iy <= 8; ++iy) {
                    const double y = range_y * static_cast<double>(iy) / 8.0;
                    for (int ix = 0; ix <= 8; ++ix) {
                        const double x = range_x * static_cast<double>(ix) / 8.0;
                        int page = -1;
                        double score = -1.0;
                        evaluate(prep, scale, x, y, page, score);
                        if (score > level_best_score) {
                            level_best_score = score;
                            level_best_page = page;
                            level_best_scale = scale;
                            level_best_x = x;
                            level_best_y = y;
                        }
                    }
                }
            }
            // El margen de refinamiento debe partir del mejor candidato global,
            // no de los valores iniciales (aún sin actualizar).
            const double crop_w = max_w * level_best_scale;
            const double crop_h = max_h * level_best_scale;
            pos_span_x = std::max(0.5, (static_cast<double>(cw) - crop_w) / 16.0);
            pos_span_y = std::max(0.5, (static_cast<double>(ch) - crop_h) / 16.0);
        } else {
            // Refinamiento local alrededor del mejor candidato anterior.
            for (int si = -2; si <= 2; ++si) {
                const double scale = std::clamp(level_best_scale + scale_span * static_cast<double>(si) / 2.0,
                                                0.4, 1.0);
                const double crop_w = max_w * scale;
                const double crop_h = max_h * scale;
                const double base_x = best_x;
                const double base_y = best_y;
                for (int iy = -2; iy <= 2; ++iy) {
                    const double y = base_y + pos_span_y * static_cast<double>(iy) / 2.0;
                    for (int ix = -2; ix <= 2; ++ix) {
                        const double x = base_x + pos_span_x * static_cast<double>(ix) / 2.0;
                        (void)crop_w;
                        (void)crop_h;
                        int page = -1;
                        double score = -1.0;
                        evaluate(prep, scale, x, y, page, score);
                        if (score > level_best_score) {
                            level_best_score = score;
                            level_best_page = page;
                            level_best_scale = scale;
                            level_best_x = std::clamp(x, 0.0,
                                std::max(0.0, static_cast<double>(cw) - max_w * scale));
                            level_best_y = std::clamp(y, 0.0,
                                std::max(0.0, static_cast<double>(ch) - max_h * scale));
                        }
                    }
                }
            }
            pos_span_x *= 0.5;
            pos_span_y *= 0.5;
            scale_span *= 0.5;
        }

        best_page = level_best_page;
        best_score = level_best_score;
        best_scale = level_best_scale;
        best_x = level_best_x;
        best_y = level_best_y;
    }

    if (best_page > 0 && best_score >= min_ncc) return best_page;
    return std::nullopt;
}

}  // namespace mint_ink
