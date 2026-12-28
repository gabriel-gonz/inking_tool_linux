#pragma once

#include "core/visual_page_matcher.hpp"

#include <string>
#include <utility>
#include <vector>

namespace mint_ink {

// Páginas del PDF en grises, para localizarlas en pantalla (usa pdftoppm).
[[nodiscard]] std::vector<GrayThumbnail> render_pdf_pages_gray(const std::string& pdf_path);

// Tamaño visible de cada página en puntos, ya rotada (usa pdfinfo).
[[nodiscard]] std::vector<std::pair<double, double>> read_pdf_page_sizes(const std::string& pdf_path);

}  // namespace mint_ink
