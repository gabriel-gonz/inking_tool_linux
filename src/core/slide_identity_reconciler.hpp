#pragma once

#include "core/presentation_session.hpp"

#include <map>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Pure policy for mapping page annotations onto a host slide sequence.
 *
 * This component deliberately knows nothing about DeckCraft, ONLYOFFICE, UNO,
 * window detection, or the canvas. Host adapters provide an ordered sequence
 * of stable identifiers; PresentationSession owns persistence and selection.
 */
class SlideIdentityReconciler {
public:
    [[nodiscard]] static bool is_valid_sequence(
        const std::vector<std::string>& slide_ids);

    /**
     * @brief Reindex annotations from the previous host sequence to the new one.
     *
     * On the first complete host snapshot, legacy page-number entries are
     * bootstrapped against that initial sequence. Later updates preserve only
     * annotations whose stable IDs still exist, and assign their new indices.
     */
    [[nodiscard]] static std::map<int, PageAnnotations> reconcile(
        const std::map<int, PageAnnotations>& pages,
        const std::vector<std::string>& previous_slide_ids,
        const std::vector<std::string>& new_slide_ids);
};

}  // namespace mint_ink
