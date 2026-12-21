#include "export/thumbnail_loader.hpp"

#include <cairo/cairo.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace mint_ink {

namespace {

std::string shell_quote(const std::string& s) {
#ifdef _WIN32
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else out += c;
    }
    out += "\"";
    return out;
#else
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
#endif
}

std::filesystem::path find_onlyoffice_x2t() {
    std::vector<std::filesystem::path> candidates;
#ifdef _WIN32
    if (const char* program_files = std::getenv("ProgramFiles")) {
        candidates.emplace_back(std::filesystem::path(program_files) /
                                "ONLYOFFICE/ DesktopEditors/converter/x2t.exe");
        candidates.emplace_back(std::filesystem::path(program_files) /
                                "ONLYOFFICE/DesktopEditors/converter/x2t.exe");
    }
    if (const char* program_files_x86 = std::getenv("ProgramFiles(x86)")) {
        candidates.emplace_back(std::filesystem::path(program_files_x86) /
                                "ONLYOFFICE/DesktopEditors/converter/x2t.exe");
    }
#else
    candidates = {
        "/opt/onlyoffice/desktopeditors/converter/x2t",
        "/usr/lib/onlyoffice/desktopeditors/converter/x2t",
        "/usr/share/onlyoffice/desktopeditors/converter/x2t",
        "/snap/onlyoffice-desktopeditors/current/opt/onlyoffice/desktopeditors/converter/x2t",
        "/var/lib/flatpak/app/org.onlyoffice.desktopeditors/current/active/files/opt/onlyoffice/desktopeditors/converter/x2t",
        "/usr/bin/x2t"
    };
#endif

    auto is_executable = [](const std::filesystem::path& path) {
#ifdef _WIN32
        return _access(path.string().c_str(), 0) == 0;
#else
        return ::access(path.c_str(), X_OK) == 0;
#endif
    };
    std::error_code ec;
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_regular_file(candidate, ec) && is_executable(candidate)) {
            return candidate;
        }
        ec.clear();
    }

    const char* path_env = std::getenv("PATH");
    if (path_env) {
#ifdef _WIN32
        constexpr char path_separator = ';';
#else
        constexpr char path_separator = ':';
#endif
        std::stringstream paths(path_env);
        std::string directory;
        while (std::getline(paths, directory, path_separator)) {
            if (directory.empty()) continue;
#ifdef _WIN32
            const auto candidate = std::filesystem::path(directory) / "x2t.exe";
#else
            const auto candidate = std::filesystem::path(directory) / "x2t";
#endif
            if (std::filesystem::is_regular_file(candidate, ec) && is_executable(candidate)) {
                return candidate;
            }
            ec.clear();
        }
    }
    return {};
}

bool convert_pptx_with_onlyoffice_x2t(const std::filesystem::path& source,
                                      const std::filesystem::path& output,
                                      std::string* error_out) {
    const auto x2t = find_onlyoffice_x2t();
    if (x2t.empty()) {
        if (error_out) {
            *error_out = "No se encontró el conversor x2t de ONLYOFFICE. "
                         "No se utilizará otro motor de oficina como alternativa.";
        }
        return false;
    }

    // Ejecutar x2t desde su propio directorio permite resolver las bibliotecas
    // compartidas que acompañan a la instalación de ONLYOFFICE Desktop Editors.
#ifdef _WIN32
    const std::string command =
        "cd /d " + shell_quote(x2t.parent_path().string()) + " && " +
        shell_quote(x2t.string()) + " " +
        shell_quote(source.string()) + " " +
        shell_quote(output.string()) + " >nul 2>nul";
#else
    const std::string command =
        "cd " + shell_quote(x2t.parent_path().string()) + " && " +
        shell_quote(x2t.string()) + " " +
        shell_quote(source.string()) + " " +
        shell_quote(output.string()) + " >/dev/null 2>&1";
#endif
    const int rc = std::system(command.c_str());
    std::error_code ec;
    if (rc != 0 || !std::filesystem::is_regular_file(output, ec) ||
        std::filesystem::file_size(output, ec) == 0) {
        if (error_out) {
            *error_out = "El conversor x2t de ONLYOFFICE no pudo generar el PDF "
                         "de miniaturas (código de salida " + std::to_string(rc) + ").";
        }
        return false;
    }
    return true;
}

std::filesystem::path make_unique_temp_dir() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("mint_ink_thumbs_" + std::to_string(now));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

}  // namespace

bool ThumbnailLoader::load_thumbnails(const DetectedDocument& doc,
                                      std::vector<GrayThumbnail>& out_thumbs,
                                      std::string* error_out) {
    out_thumbs.clear();
    if (!doc.valid()) {
        if (error_out) *error_out = "Documento inválido.";
        return false;
    }

    const std::filesystem::path tmp_dir = make_unique_temp_dir();
    auto cleanup = [&tmp_dir]() {
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);
    };

    std::filesystem::path pdf_path(doc.file_path);
    if (doc.format == DocumentFormat::PPTX) {
        const std::filesystem::path converted =
            tmp_dir / (std::filesystem::path(doc.file_path).stem().string() + ".pdf");
        std::string conversion_error;
        if (!convert_pptx_with_onlyoffice_x2t(doc.file_path, converted, &conversion_error)) {
            cleanup();
            if (error_out) *error_out = conversion_error;
            return false;
        }
        pdf_path = converted;
    }

    const std::filesystem::path prefix = tmp_dir / "page";
    const std::string ppm_cmd = "pdftoppm -png -r 36 " +
                                shell_quote(pdf_path.string()) + " " +
                                shell_quote(prefix.string()) +
#ifdef _WIN32
                                " >nul 2>nul";
#else
                                " >/dev/null 2>&1";
#endif
    if (std::system(ppm_cmd.c_str()) != 0) {
        cleanup();
        if (error_out) *error_out = "No se pudo ejecutar pdftoppm para generar miniaturas.";
        return false;
    }

    std::vector<std::filesystem::path> png_files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(tmp_dir, ec)) {
        if (ec) break;
        if (entry.path().extension() == ".png") {
            png_files.push_back(entry.path());
        }
    }
    std::sort(png_files.begin(), png_files.end());

    for (const auto& png_path : png_files) {
        cairo_surface_t* surf = cairo_image_surface_create_from_png(png_path.string().c_str());
        if (cairo_surface_status(surf) == CAIRO_STATUS_SUCCESS) {
            cairo_surface_flush(surf);
            const int w = cairo_image_surface_get_width(surf);
            const int h = cairo_image_surface_get_height(surf);
            const int stride = cairo_image_surface_get_stride(surf);
            const uint8_t* data = cairo_image_surface_get_data(surf);
            GrayThumbnail thumb = VisualPageMatcher::downsample_bgra(data, w, h, stride);
            if (thumb.valid()) {
                out_thumbs.push_back(std::move(thumb));
            }
        }
        cairo_surface_destroy(surf);
    }

    cleanup();
    if (out_thumbs.empty()) {
        if (error_out) *error_out = "No se generaron miniaturas del documento.";
        return false;
    }
    return true;
}

}  // namespace mint_ink
