#include "platform/user_dirs.hpp"

#include <glib.h>

namespace mint_ink {

namespace {

std::filesystem::path home_directory() {
    const char* home = g_get_home_dir();
    return (home && *home) ? std::filesystem::path(home) : std::filesystem::path(".");
}

}  // namespace

std::filesystem::path pictures_directory() {
    // GLib reads ~/.config/user-dirs.dirs, so the returned path is the localized
    // one configured by the desktop (e.g. ~/Imágenes on a Spanish system).
    const char* pictures = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
    if (pictures && *pictures) {
        return std::filesystem::path(pictures);
    }
    return home_directory() / "Pictures";
}

std::filesystem::path default_export_directory() {
    return pictures_directory() / "Mint Ink Toolbar";
}

}  // namespace mint_ink
