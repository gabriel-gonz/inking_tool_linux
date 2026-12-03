#include "core/path_sanitizer.hpp"

#include <system_error>
#include <vector>

namespace mint_ink {

namespace {

bool is_within_directory(const std::filesystem::path& candidate,
                         const std::filesystem::path& root) {
    auto root_it = root.begin();
    auto cand_it = candidate.begin();
    for (; root_it != root.end(); ++root_it, ++cand_it) {
        if (cand_it == candidate.end() || *cand_it != *root_it) {
            return false;
        }
    }
    return true;
}

std::optional<std::filesystem::path> canonicalize_allowing_missing_leaf(
    const std::filesystem::path& raw_path) {
    std::error_code ec;
    std::filesystem::path probe = raw_path;
    std::vector<std::filesystem::path> missing_suffix;

    while (!probe.empty() && !std::filesystem::exists(probe, ec)) {
        const auto filename = probe.filename();
        if (filename == ".." || filename == ".") {
            return std::nullopt;
        }
        missing_suffix.push_back(filename);
        auto parent = probe.parent_path();
        if (parent == probe) {
            break;
        }
        probe = std::move(parent);
    }

    if (probe.empty() || !std::filesystem::exists(probe, ec)) {
        return std::nullopt;
    }

    auto resolved = std::filesystem::canonical(probe, ec);
    if (ec) {
        return std::nullopt;
    }

    for (auto it = missing_suffix.rbegin(); it != missing_suffix.rend(); ++it) {
        resolved /= *it;
    }
    return resolved;
}

}  // namespace

std::filesystem::path expand_home_prefix(std::string_view path_str,
                                         const std::filesystem::path& home_dir) {
    if (path_str == "~") {
        return home_dir;
    }
    if (path_str.size() >= 2 && path_str[0] == '~' && path_str[1] == '/') {
        return home_dir / std::filesystem::path(path_str.substr(2));
    }
    return std::filesystem::path(path_str);
}

SanitizedPathResult sanitize_export_path(std::string_view requested_path,
                                           const std::filesystem::path& home_dir,
                                           std::string_view default_export_dir,
                                           std::string_view default_filename) {
    std::error_code ec;
    const auto canonical_home = std::filesystem::canonical(home_dir, ec);
    if (ec || canonical_home.empty()) {
        return {false, {}, "Invalid user home directory"};
    }

    std::filesystem::path target;
    if (requested_path.empty()) {
        target = expand_home_prefix(default_export_dir, canonical_home) / std::filesystem::path(default_filename);
    } else {
        target = expand_home_prefix(requested_path, canonical_home);
        if (target.is_relative()) {
            target = canonical_home / target;
        }
    }

    // Reject explicit parent-traversal segments before canonicalization as well.
    for (const auto& part : target) {
        if (part == "..") {
            return {false, {}, "Path traversal sequences are forbidden"};
        }
    }

    const auto resolved = canonicalize_allowing_missing_leaf(target);
    if (!resolved.has_value()) {
        return {false, {}, "Unable to canonicalize target path"};
    }

    if (!is_within_directory(*resolved, canonical_home) || *resolved == canonical_home) {
        return {false, {}, "Export path must stay within $HOME"};
    }

    return {true, *resolved, {}};
}

}  // namespace mint_ink
