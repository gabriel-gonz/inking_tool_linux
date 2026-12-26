#pragma once

#include "core/presentation_session.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace mint_ink {

struct TitleDocumentCandidate {
    std::string filename;
    DocumentFormat format{DocumentFormat::UNKNOWN};
};

/**
 * @brief Extracts a .pdf, .pptx or .pptm filename from an application window title.
 */
[[nodiscard]] std::optional<TitleDocumentCandidate> extract_document_candidate_from_title(
    const std::string& window_title);

/**
 * @brief Extracts a probable document stem (without extension) from a window title.
 */
[[nodiscard]] std::string document_stem_from_title(const std::string& window_title);

/**
 * @brief Decodes a file:// URI (percent-encoding) into a local path string.
 */
[[nodiscard]] std::string decode_file_uri(const std::string& uri);

/**
 * @brief Searches a GTK/Freedesktop recently-used.xbel file for a matching filename.
 */
[[nodiscard]] std::optional<std::string> find_in_recently_used_xbel(
    const std::filesystem::path& xbel_path,
    const std::string& target_filename);

}  // namespace mint_ink
