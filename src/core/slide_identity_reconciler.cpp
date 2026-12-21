#include "core/slide_identity_reconciler.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace mint_ink {

bool SlideIdentityReconciler::is_valid_sequence(
    const std::vector<std::string>& slide_ids) {
    return !slide_ids.empty() &&
        std::all_of(slide_ids.begin(), slide_ids.end(),
                    [](const std::string& id) { return !id.empty(); }) &&
        std::set<std::string>(slide_ids.begin(), slide_ids.end()).size() ==
            slide_ids.size();
}

std::map<int, PageAnnotations> SlideIdentityReconciler::reconcile(
    const std::map<int, PageAnnotations>& pages,
    const std::vector<std::string>& previous_slide_ids,
    const std::vector<std::string>& new_slide_ids) {
    if (!is_valid_sequence(new_slide_ids)) return pages;

    std::map<std::string, PageAnnotations> by_identity;
    for (const auto& [old_number, original] : pages) {
        PageAnnotations annotations = original;

        // Legacy entries are indexed only until the first complete host
        // snapshot. Bootstrap them once; never infer identity from a later
        // sequence, because that could silently move ink to another slide.
        if (previous_slide_ids.empty()) {
            if (old_number < 1 ||
                static_cast<std::size_t>(old_number) > new_slide_ids.size()) {
                continue;
            }
            annotations.slide_id =
                new_slide_ids[static_cast<std::size_t>(old_number - 1)];
        }

        if (!annotations.slide_id.empty()) {
            by_identity[annotations.slide_id] = std::move(annotations);
        }
    }

    std::map<int, PageAnnotations> remapped;
    for (std::size_t i = 0; i < new_slide_ids.size(); ++i) {
        const auto found = by_identity.find(new_slide_ids[i]);
        if (found == by_identity.end()) continue;

        PageAnnotations entry = found->second;
        entry.page_number = static_cast<int>(i) + 1;
        entry.slide_id = new_slide_ids[i];
        remapped.emplace(entry.page_number, std::move(entry));
    }
    return remapped;
}

}  // namespace mint_ink
