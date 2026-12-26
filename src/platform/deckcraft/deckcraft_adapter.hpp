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
 * Owns DeckCraft's CLI transport, JSON response parsing, active-document
 * validation, slide selection, and native-save coordination. The coordinator
 * consumes only this editor-neutral selection value; slide identity policy
 * remains in PresentationSession and SlideIdentityReconciler.
 */
class DeckCraftAdapter {
public:
    [[nodiscard]] static std::optional<std::string> detect_active_pptx();

    // std::nullopt si DeckCraft no responde.
    [[nodiscard]] static std::optional<bool> is_document_open(const std::string& path);

    [[nodiscard]] static bool is_presenting();

    [[nodiscard]] static bool query_selection(
        const std::string& expected_path,
        DeckCraftSlideSelection& selection);

    [[nodiscard]] static bool save_active_pptx(
        const std::string& expected_path,
        std::string* error_out = nullptr);
};

}  // namespace mint_ink
