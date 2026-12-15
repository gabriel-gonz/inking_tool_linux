#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace mint_ink {

struct GrayThumbnail {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;

    [[nodiscard]] bool valid() const noexcept {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }
};

/**
 * @brief Matches a live screen/window capture against pre-rendered slide/page thumbnails using NCC.
 */
class VisualPageMatcher {
public:
    static constexpr int kDefaultWidth = 96;
    static constexpr int kDefaultHeight = 54;

    void clear();
    void set_thumbnails(std::vector<GrayThumbnail> thumbnails);

    [[nodiscard]] int page_count() const noexcept {
        return static_cast<int>(thumbnails_.size());
    }

    /**
     * @brief Downsamples a BGRA/ARGB32/RGBA pixel buffer into a grayscale thumbnail.
     */
    [[nodiscard]] static GrayThumbnail downsample_bgra(
        const uint8_t* data, int src_w, int src_h, int stride_bytes,
        int dst_w = kDefaultWidth, int dst_h = kDefaultHeight);

    /**
     * @brief Returns the 1-based page number with highest normalized cross-correlation >= min_ncc.
     */
    [[nodiscard]] std::optional<int> match_page(const GrayThumbnail& capture,
                                                double min_ncc = 0.65) const;

    /**
     * @brief Busca la página cuyo contenido coincide con alguna región de la captura.
     *
     * La captura puede incluir el marco de la aplicación (panel de diapositivas,
     * barras de herramientas, etc.). Se busca la región con proporción de
     * diapositiva y mejor correlación contra las miniaturas, usando búsqueda
     * multirresolución para mantener el coste bajo.
     */
    [[nodiscard]] std::optional<int> match_page_in_capture(const GrayThumbnail& capture,
                                                           double min_ncc = 0.65) const;

    [[nodiscard]] static double compute_ncc(const GrayThumbnail& a, const GrayThumbnail& b);

private:
    std::vector<GrayThumbnail> thumbnails_;
};

}  // namespace mint_ink
