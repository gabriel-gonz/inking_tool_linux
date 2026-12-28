#pragma once

#include <filesystem>
#include <string>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mint_ink {

class PresentationSession;

struct PowerPointSlideSelection {
    std::uintptr_t window_id{0};
    int page_number{0};
    std::vector<std::string> slide_ids;
};

// Resolves the full path of the presentation attached to the exact detected
// PowerPoint window. Uses both editing and slide-show window collections.
[[nodiscard]] bool resolve_open_powerpoint_document(
    std::uintptr_t expected_window_id,
    std::filesystem::path& presentation_path,
    std::string* error_out = nullptr);

// Queries the exact detected PowerPoint window through the same COM bridge
// used by the exporter. Failure means the caller must not assign ink.
// allow_cached_sequence avoids re-reading every slide ID when the slide count
// and the active slide position still match the last full read.
[[nodiscard]] bool query_open_powerpoint_slide_selection(
    const std::filesystem::path& presentation_path,
    std::uintptr_t expected_window_id,
    PowerPointSlideSelection& selection,
    std::string* error_out = nullptr,
    bool allow_cached_sequence = false);

// Exports the matching presentation from a running Microsoft PowerPoint instance
// to a temporary PDF. It never saves or modifies the source presentation.
[[nodiscard]] bool export_open_powerpoint_presentation_to_pdf(
    const std::filesystem::path& presentation_path,
    const std::filesystem::path& pdf_path,
    std::string* error_out = nullptr);

// Saves Mint Ink annotations into the exact open PowerPoint presentation via COM.
[[nodiscard]] bool save_open_powerpoint_annotations(
    const PresentationSession& session,
    std::string* error_out = nullptr);

// Exports each slide of the exact open presentation as an ordered PNG sequence.
[[nodiscard]] bool export_open_powerpoint_presentation_to_pngs(
    const std::filesystem::path& presentation_path,
    const std::filesystem::path& output_dir,
    std::size_t expected_slide_count,
    std::string* error_out = nullptr);

}  // namespace mint_ink
