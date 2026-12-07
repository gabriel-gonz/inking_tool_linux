#pragma once

#include <filesystem>

namespace mint_ink {

/**
 * @brief Returns the user's home directory using native platform APIs.
 */
[[nodiscard]] std::filesystem::path user_home_directory();

/**
 * @brief Returns the OS "Pictures" directory, localized (e.g. ~/Imágenes or C:\Users\...\Pictures).
 */
[[nodiscard]] std::filesystem::path pictures_directory();

/**
 * @brief Dedicated snapshot folder inside the OS Pictures directory: <Pictures>/Mint Ink Toolbar.
 */
[[nodiscard]] std::filesystem::path default_export_directory();

}  // namespace mint_ink
