#pragma once

#include "core/visual_page_matcher.hpp"

#include <map>
#include <string>
#include <vector>

namespace mint_ink {

// Rectángulo que ocupa en pantalla una página del PDF (entera, aunque parte
// quede fuera de la vista), en las mismas coordenadas que los trazos.
struct PdfPageRect {
    int page{0};
    double x{0.0};
    double y{0.0};
    double width{0.0};
    double height{0.0};
};

// Páginas visibles en el momento de dibujar cada trazo, por ID de trazo.
using PdfStrokePlacements = std::map<std::string, std::vector<PdfPageRect>>;

/**
 * @brief Localiza en una captura en grises las páginas visibles de un PDF.
 *
 * `pages` son las páginas rasterizadas, en orden. Solo considera las columnas
 * cercanas a `near_x`. Si no puede identificar una página con certeza, la omite.
 */
[[nodiscard]] std::vector<PdfPageRect> locate_pdf_pages(
    const GrayThumbnail& screen, const std::vector<GrayThumbnail>& pages, double near_x);

}  // namespace mint_ink
