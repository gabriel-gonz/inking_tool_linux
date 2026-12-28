#include "core/pdf_page_locator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace mint_ink {
namespace {

constexpr int kEdgeContrast = 4;      // página blanca sobre fondo gris claro
constexpr int kMinEdgeRun = 80;       // alto mínimo visible de una página
constexpr int kMinPageWidth = 120;
constexpr std::size_t kMaxColumns = 24;
constexpr int kMatchWidth = 128;
constexpr double kMinScore = 0.6;
constexpr int kFineWidth = 384;
constexpr std::size_t kFineCandidates = 16;
constexpr double kAmbiguityMargin = 0.004;

struct Run {
    int top;
    int bottom;
};

struct Column {
    int x;
    int longest;
    std::vector<Run> runs;
};

struct Plane {
    int width{0};
    int height{0};
    std::vector<float> pixels;

    // Fila interpolada: permite desplazamientos fraccionarios.
    [[nodiscard]] float at(int x, double y) const {
        const int y0 = std::clamp(static_cast<int>(y), 0, height - 1);
        const int y1 = std::min(y0 + 1, height - 1);
        const float t = static_cast<float>(std::clamp(y - y0, 0.0, 1.0));
        return pixels[y0 * width + x] * (1 - t) + pixels[y1 * width + x] * t;
    }
};

// Reduce la región por promedio de áreas, ponderando los píxeles parciales
// para que el texto fino no se distorsione según la escala.
Plane resample(const GrayThumbnail& src, int left, int top, int w, int h, int dst_w, int dst_h) {
    struct Span { int first; std::vector<float> weights; };
    const auto spans = [](int start, int length, int count, int limit) {
        std::vector<Span> out(count);
        const double step = static_cast<double>(length) / count;
        for (int i = 0; i < count; ++i) {
            const double from = std::clamp(start + i * step, 0.0, limit - 1.0);
            const double to = std::clamp(start + (i + 1) * step, from + 1e-3, double(limit));
            out[i].first = static_cast<int>(from);
            for (int p = out[i].first; p < to; ++p) {
                out[i].weights.push_back(static_cast<float>(
                    (std::min<double>(to, p + 1) - std::max<double>(from, p)) / (to - from)));
            }
        }
        return out;
    };
    const auto columns = spans(left, w, dst_w, src.width);
    const auto rows = spans(top, h, dst_h, src.height);
    Plane out{dst_w, dst_h, std::vector<float>(static_cast<std::size_t>(dst_w) * dst_h)};
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            float sum = 0;
            for (std::size_t j = 0; j < rows[y].weights.size(); ++j) {
                const uint8_t* line = &src.pixels[(rows[y].first + j) * src.width];
                float row_sum = 0;
                for (std::size_t i = 0; i < columns[x].weights.size(); ++i) {
                    row_sum += line[columns[x].first + i] * columns[x].weights[i];
                }
                sum += row_sum * rows[y].weights[j];
            }
            out.pixels[y * dst_w + x] = sum;
        }
    }
    return out;
}

std::vector<Column> find_edge_columns(const GrayThumbnail& s) {
    std::vector<Column> columns;
    for (int x = 1; x < s.width; ++x) {
        Column column{x, 0, {}};
        int start = -1;
        for (int y = 0; y <= s.height; ++y) {
            const bool edge = y < s.height &&
                std::abs(int(s.pixels[y * s.width + x]) - int(s.pixels[y * s.width + x - 1])) >=
                    kEdgeContrast;
            if (edge && start < 0) start = y;
            if (!edge && start >= 0) {
                if (y - start >= kMinEdgeRun) {
                    column.runs.push_back({start, y});
                    column.longest = std::max(column.longest, y - start);
                }
                start = -1;
            }
        }
        if (column.runs.empty()) continue;
        // Borde y sombra ocupan columnas contiguas: se conserva la primera
        // transición, o la más larga si las siguientes la superan.
        if (!columns.empty() && x - columns.back().x <= 3) {
            if (column.longest > columns.back().longest) columns.back() = std::move(column);
            continue;
        }
        columns.push_back(std::move(column));
    }
    std::stable_sort(columns.begin(), columns.end(),
                     [](const Column& a, const Column& b) { return a.longest > b.longest; });
    if (columns.size() > kMaxColumns) columns.resize(kMaxColumns);
    std::sort(columns.begin(), columns.end(),
              [](const Column& a, const Column& b) { return a.x < b.x; });
    return columns;
}

double correlate(const Plane& strip, const Plane& page, double offset) {
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
    for (int y = 0; y < strip.height; ++y) {
        for (int x = 0; x < strip.width; ++x) {
            const double a = strip.pixels[y * strip.width + x];
            const double b = page.at(x, y + offset);
            sa += a; sb += b; saa += a * a; sbb += b * b; sab += a * b;
        }
    }
    const double n = static_cast<double>(strip.pixels.size());
    const double va = saa - sa * sa / n;
    const double vb = sbb - sb * sb / n;
    if (va <= n || vb <= n) return 0.0;  // zona lisa: no identifica nada
    return (sab - sa * sb / n) / std::sqrt(va * vb);
}

struct Candidate {
    double score{0.0};
    PdfPageRect rect;
};

}  // namespace

std::vector<PdfPageRect> locate_pdf_pages(
    const GrayThumbnail& screen, const std::vector<GrayThumbnail>& pages, double near_x) {
    if (!screen.valid() || pages.empty()) return {};

    const auto columns = find_edge_columns(screen);
    std::vector<Candidate> found;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        for (std::size_t j = i + 1; j < columns.size(); ++j) {
            const int left = columns[i].x;
            const int width = columns[j].x - left;
            // Se admite empezar el trazo en el margen junto a la página.
            if (width < kMinPageWidth || near_x < left - width / 2.0 ||
                near_x > columns[j].x + width / 2.0) {
                continue;
            }
            for (const Run& a : columns[i].runs) {
                for (const Run& b : columns[j].runs) {
                    const int top = std::max(a.top, b.top);
                    const int visible = std::min(a.bottom, b.bottom) - top;
                    if (visible < kMinEdgeRun) continue;

                    const double scale = static_cast<double>(kMatchWidth) / width;
                    const int rows = std::max(1, static_cast<int>(std::lround(visible * scale)));
                    const Plane strip = resample(screen, left, top, width, visible, kMatchWidth, rows);

                    struct Coarse {
                        double score;
                        std::size_t page;
                        double offset;  // en filas de la pasada gruesa
                        double height;  // alto de la página en pantalla
                    };
                    std::vector<Coarse> coarse;
                    for (std::size_t p = 0; p < pages.size(); ++p) {
                        const auto& thumb = pages[p];
                        if (!thumb.valid()) continue;
                        const double height =
                            static_cast<double>(width) * thumb.height / thumb.width;
                        if (visible > height + 4) continue;
                        const Plane page = resample(
                            thumb, 0, 0, thumb.width, thumb.height, kMatchWidth,
                            std::max(1, static_cast<int>(std::lround(height * scale))));
                        const int last = std::max(0, page.height - rows);
                        std::vector<double> scores(last + 1);
                        for (int off = 0; off <= last; ++off) {
                            scores[off] = correlate(strip, page, off);
                        }
                        // Cada máximo local: el texto repetido tiene varios.
                        for (int off = 0; off <= last; ++off) {
                            if (scores[off] < kMinScore - 0.3 ||
                                (off > 0 && scores[off - 1] > scores[off]) ||
                                (off < last && scores[off + 1] > scores[off])) {
                                continue;
                            }
                            coarse.push_back({scores[off], p, static_cast<double>(off), height});
                        }
                    }
                    std::sort(coarse.begin(), coarse.end(),
                              [](const Coarse& l, const Coarse& r) { return l.score > r.score; });
                    if (coarse.size() > kFineCandidates) coarse.resize(kFineCandidates);
                    if (coarse.empty()) continue;

                    // Segunda pasada con detalle suficiente para leer diferencias
                    // pequeñas entre páginas parecidas. El borde detectado puede
                    // ser el de la sombra, así que se ajusta también en horizontal.
                    const int fine_width = std::min(width, kFineWidth);
                    std::vector<Candidate> refined(coarse.size());
                    for (int dx = -1; dx <= 2; ++dx) {
                        for (int shrink = 0; shrink <= 3; ++shrink) {
                            const int page_left = left + dx;
                            const int page_width = width - shrink;
                            const double fine_scale =
                                static_cast<double>(fine_width) / page_width;
                            const Plane fine_strip = resample(
                                screen, page_left, top, page_width, visible, fine_width,
                                std::max(1, static_cast<int>(std::lround(visible * fine_scale))));
                            // Primero se elige el ajuste con el mejor candidato;
                            // los demás se comparan con ese mismo ajuste.
                            std::vector<Candidate> current;
                            for (const auto& c : coarse) {
                                const auto& thumb = pages[c.page];
                                const double height = static_cast<double>(page_width) *
                                                      thumb.height / thumb.width;
                                const Plane page = resample(
                                    thumb, 0, 0, thumb.width, thumb.height, fine_width,
                                    std::max(1, static_cast<int>(
                                                    std::lround(height * fine_scale))));
                                const double last =
                                    std::max(0, page.height - fine_strip.height);
                                const double center = c.offset * fine_scale / scale;
                                const double reach = fine_scale / scale;
                                double best = 0.0;
                                double best_offset = 0.0;
                                for (double off = std::max(0.0, center - reach);
                                     off <= std::min(last, center + reach) + 1e-9; off += 0.5) {
                                    const double score = correlate(fine_strip, page, off);
                                    if (score > best) { best = score; best_offset = off; }
                                }
                                current.push_back(
                                    {best, {static_cast<int>(c.page) + 1,
                                            static_cast<double>(page_left),
                                            top - best_offset / fine_scale,
                                            static_cast<double>(page_width), height}});
                            }
                            const auto top_score = [](const std::vector<Candidate>& list) {
                                double value = 0.0;
                                for (const auto& item : list) value = std::max(value, item.score);
                                return value;
                            };
                            if (top_score(current) > top_score(refined)) {
                                refined = std::move(current);
                            }
                        }
                    }
                    for (const auto& candidate : refined) {
                        if (candidate.score >= kMinScore) found.push_back(candidate);
                    }
                }
            }
        }
    }

    std::sort(found.begin(), found.end(),
              [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

    const auto overlaps = [](const PdfPageRect& a, const PdfPageRect& b) {
        return a.x < b.x + b.width - 4 && b.x < a.x + a.width - 4 &&
               a.y < b.y + b.height - 4 && b.y < a.y + a.height - 4;
    };
    const auto same_place = [](const PdfPageRect& a, const PdfPageRect& b) {
        return a.page == b.page && std::abs(a.x - b.x) < 6 && std::abs(a.y - b.y) < 6 &&
               std::abs(a.width - b.width) < 8;
    };

    std::vector<PdfPageRect> result;
    std::vector<PdfPageRect> rejected;
    for (const auto& candidate : found) {
        const auto blocks = [&](const PdfPageRect& r) { return overlaps(r, candidate.rect); };
        if (std::any_of(result.begin(), result.end(), blocks) ||
            std::any_of(rejected.begin(), rejected.end(), blocks)) {
            continue;
        }
        // Dos lugares distintos casi igual de buenos: no adivinar.
        const bool ambiguous = std::any_of(found.begin(), found.end(), [&](const Candidate& other) {
            return overlaps(other.rect, candidate.rect) &&
                   !same_place(other.rect, candidate.rect) &&
                   candidate.score - other.score < kAmbiguityMargin;
        });
        (ambiguous ? rejected : result).push_back(candidate.rect);
    }
    return result;
}

}  // namespace mint_ink
