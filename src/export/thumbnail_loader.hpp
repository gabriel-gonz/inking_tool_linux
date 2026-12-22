#pragma once

#include "core/presentation_session.hpp"
#include "core/visual_page_matcher.hpp"

#include <string>
#include <vector>

namespace mint_ink {

class ThumbnailLoader {
public:
    /**
     * @brief Renders low-res grayscale thumbnails for each page/slide of a .pdf, .pptx or .pptm file.
     *
     * Uses the ONLYOFFICE x2t engine for OOXML presentations (.pptx/.pptm)
     * and pdftoppm to rasterize the resulting PDF.
     */
    [[nodiscard]] static bool load_thumbnails(const DetectedDocument& doc,
                                              std::vector<GrayThumbnail>& out_thumbs,
                                              std::string* error_out = nullptr);
};

}  // namespace mint_ink
