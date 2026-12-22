#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mint_ink {

struct PowerPointSlideSelection {
    std::uintptr_t window_id{0};
    int page_number{0};
    std::vector<std::string> slide_ids;
};

// Queries the exact PowerPoint window detected by Mint Ink. Returns false if
// COM cannot confirm both the window and its active slide; callers must fail closed.
[[nodiscard]] bool query_powerpoint_slide_selection(
    const std::filesystem::path& presentation_path,
    std::uintptr_t expected_window_id,
    PowerPointSlideSelection& selection,
    std::string* error_out = nullptr);

}  // namespace mint_ink
