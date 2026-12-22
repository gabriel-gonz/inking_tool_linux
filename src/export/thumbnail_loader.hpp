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
     * Uses the open PowerPoint instance through COM on Windows when the exact
     * document is already open, falling back to ONLYOFFICE x2t. Linux uses x2t.
     * pdftoppm rasterizes the resulting PDF on both platforms.
     */
    [[nodiscard]] static bool load_thumbnails(const DetectedDocument& doc,
                                              std::vector<GrayThumbnail>& out_thumbs,
                                              std::string* error_out = nullptr);
};

}  // namespace mint_ink
