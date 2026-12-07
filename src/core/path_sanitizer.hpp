#pragma once

#include <filesystem>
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
 *
 * @param requested_path      Explicit target (may be empty to use the default directory).
 * @param home_dir            User home directory.
 * @param default_export_dir  Directory used when requested_path is empty (supports "~/").
 * @param default_filename    File name appended to the default directory.
 * @param extra_allowed_root  Optional additional root that is also considered safe,
 *                            e.g. the OS Pictures folder (which can live outside $HOME).
 */
[[nodiscard]] SanitizedPathResult sanitize_export_path(
    const std::filesystem::path& requested_path,
    const std::filesystem::path& home_dir,
    const std::filesystem::path& default_export_dir,
    std::string_view default_filename = "annotation.png",
    const std::filesystem::path& extra_allowed_root = {});

[[nodiscard]] std::filesystem::path expand_home_prefix(
    const std::filesystem::path& path,
    const std::filesystem::path& home_dir);

}  // namespace mint_ink
