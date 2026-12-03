#pragma once

#include "core/types.hpp"

#include <filesystem>
#include <string>

namespace mint_ink {

struct ConfigLoadResult {
    AppConfig config{};
    bool recovered_from_corruption{false};
    std::string message;
};

/**
 * @brief Loads, validates, and atomically persists config.json with strict POSIX permissions.
 */
class ConfigManager {
public:
    explicit ConfigManager(std::filesystem::path config_path = default_config_path());

    [[nodiscard]] static std::filesystem::path default_config_path();

    [[nodiscard]] ConfigLoadResult load();
    [[nodiscard]] bool save(const AppConfig& config, std::string* error_out = nullptr) const;
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return config_path_; }

private:
    std::filesystem::path config_path_;

    static void ensure_secure_directory(const std::filesystem::path& dir);
};

}  // namespace mint_ink
