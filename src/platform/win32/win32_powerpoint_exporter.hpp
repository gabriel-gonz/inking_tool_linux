#pragma once

#include <filesystem>
#include <string>
#include <cstddef>

namespace mint_ink {

// Exports the matching presentation from a running Microsoft PowerPoint instance
// to a temporary PDF. It never saves or modifies the source presentation.
[[nodiscard]] bool export_open_powerpoint_presentation_to_pdf(
    const std::filesystem::path& presentation_path,
    const std::filesystem::path& pdf_path,
    std::string* error_out = nullptr);

}  // namespace mint_ink


// Exports each slide of the exact open presentation as an ordered PNG sequence.
[[nodiscard]] bool export_open_powerpoint_presentation_to_pngs(
    const std::filesystem::path& presentation_path,
    const std::filesystem::path& output_dir,
    std::size_t expected_slide_count,
    std::string* error_out = nullptr);
