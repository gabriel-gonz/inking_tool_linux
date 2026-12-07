#pragma once

#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Copies an encoded PNG image to the system clipboard.
 *
 * Uses GDK, so the same implementation works on X11 and Win32.
 */
bool copy_png_to_clipboard(const std::vector<unsigned char>& png, std::string* error_out = nullptr);

}  // namespace mint_ink
