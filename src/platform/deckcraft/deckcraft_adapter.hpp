#pragma once

#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Native slide state reported by the active DeckCraft document.
 *
 * The adapter is the only layer that exposes DeckCraft's control/CLI contract
 * to the presentation coordinator. The returned page number is 1-based.
 */
struct DeckCraftSlideSelection {
    int page_number{0};
    int total_pages{0};
    std::vector<std::string> slide_ids;
};

/**
 * @brief DeckCraft-specific presentation host boundary.
 *
 * This first extraction deliberately delegates to the already validated
 * DocumentDetector implementation. The transport and parsing logic can move
 * behind this boundary in a later change without changing PresentationSession
 * or the coordinator's synchronization policy.
 */
class DeckCraftAdapter {
public:
    [[nodiscard]] static std::optional<std::string> detect_active_pptx();

    [[nodiscard]] static bool query_selection(
        const std::string& expected_path,
        DeckCraftSlideSelection& selection);

    [[nodiscard]] static bool save_active_pptx(
        const std::string& expected_path,
        std::string* error_out = nullptr);
};

}  // namespace mint_ink
