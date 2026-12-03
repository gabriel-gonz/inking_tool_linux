#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace mint_ink {

struct SanitizedPathResult {
    bool ok{false};
    std::filesystem::path resolved_path;
    std::string error_reason;
};

/**
 * @brief Validates and canonicalizes snapshot export paths so they cannot escape $HOME.
 */
[[nodiscard]] SanitizedPathResult sanitize_export_path(
    std::string_view requested_path,
    const std::filesystem::path& home_dir,
    std::string_view default_export_dir,
    std::string_view default_filename = "annotation.png");

[[nodiscard]] std::filesystem::path expand_home_prefix(
    std::string_view path_str,
    const std::filesystem::path& home_dir);

}  // namespace mint_ink
