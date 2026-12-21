#include "platform/deckcraft/deckcraft_adapter.hpp"

#include "platform/document_detector.hpp"

#ifndef _WIN32

namespace mint_ink {

bool DeckCraftAdapter::query_selection(
    const std::string& expected_path,
    DeckCraftSlideSelection& selection) {
    return DocumentDetector::get_deckcraft_selection(
        expected_path, &selection.page_number, &selection.total_pages,
        &selection.slide_ids);
}

bool DeckCraftAdapter::save_active_pptx(
    const std::string& expected_path,
    std::string* error_out) {
    return DocumentDetector::save_deckcraft_active_pptx(expected_path, error_out);
}

}  // namespace mint_ink

#endif
