#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace mint_ink {

/**
 * @brief Converts a UTF-8 string (config file, D-Bus, JSON) into a filesystem path.
 */
[[nodiscard]] inline std::filesystem::path path_from_utf8(std::string_view text) {
    const std::u8string u8(reinterpret_cast<const char8_t*>(text.data()), text.size());
    return std::filesystem::path(u8);
}

/**
 * @brief Converts a filesystem path into a UTF-8 string (D-Bus, JSON, logs).
 */
[[nodiscard]] inline std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

}  // namespace mint_ink
