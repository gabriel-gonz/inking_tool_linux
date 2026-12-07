#include "platform/user_dirs.hpp"

#include <windows.h>
#include <shlobj.h>

namespace mint_ink {

namespace {

std::filesystem::path home_directory() {
    wchar_t buffer[32767]{};
    const DWORD length = GetEnvironmentVariableW(
        L"USERPROFILE", buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])));
    if (length > 0 && length < sizeof(buffer) / sizeof(buffer[0])) {
        return std::filesystem::path(buffer);
    }
    return std::filesystem::path(L".");
}

}  // namespace

std::filesystem::path pictures_directory() {
    // FOLDERID_Pictures resolves to the real localized folder (Pictures/Imágenes),
    // including redirections such as OneDrive, and keeps Unicode in wchar_t.
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) {
        std::filesystem::path result(raw);
        CoTaskMemFree(raw);
        if (!result.empty()) {
            return result;
        }
    }
    return home_directory() / L"Pictures";
}

std::filesystem::path default_export_directory() {
    return pictures_directory() / L"Mint Ink Toolbar";
}

}  // namespace mint_ink
