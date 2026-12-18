#include "core/presentation_adapter.hpp"

#include <algorithm>
#include <set>

namespace mint_ink {

bool PresentationSnapshot::has_valid_slide_selection() const noexcept {
    return document.valid() &&
           active_slide_number >= 1 &&
           total_slides >= 1 &&
           active_slide_number <= total_slides;
}

bool PresentationSnapshot::has_stable_slide_identities() const noexcept {
    if (!has_valid_slide_selection() ||
        slide_ids.size() != static_cast<std::size_t>(total_slides)) {
        return false;
    }

    std::set<std::string> unique_ids;
    for (const auto& id : slide_ids) {
        if (id.empty() || !unique_ids.insert(id).second) {
            return false;
        }
    }
    return true;
}

void PresentationAdapterRegistry::register_adapter(IPresentationAdapter& adapter) {
    const auto existing = std::find_if(
        adapters_.begin(), adapters_.end(),
        [&adapter](const IPresentationAdapter* item) {
            return item && item->application() == adapter.application();
        });

    if (existing == adapters_.end()) {
        adapters_.push_back(&adapter);
    } else {
        *existing = &adapter;
    }
}

IPresentationAdapter* PresentationAdapterRegistry::find(
    FocusedApp application) const noexcept {
    const auto it = std::find_if(
        adapters_.begin(), adapters_.end(),
        [application](const IPresentationAdapter* adapter) {
            return adapter && adapter->application() == application;
        });
    return it == adapters_.end() ? nullptr : *it;
}

}  // namespace mint_ink
