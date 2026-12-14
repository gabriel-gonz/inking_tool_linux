#include "export/thumbnail_loader.hpp"

#include <cairo/cairo.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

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
        const std::string cmd = "soffice --headless --convert-to pdf --outdir " +
                                shell_quote(tmp_dir.string()) + " " +
                                shell_quote(doc.file_path) +
#ifdef _WIN32
                                " >nul 2>nul";
#else
                                " >/dev/null 2>&1";
#endif
        const int rc = std::system(cmd.c_str());
        std::filesystem::path converted = tmp_dir / (std::filesystem::path(doc.file_path).stem().string() + ".pdf");
        std::error_code ec;
        if (rc != 0 || !std::filesystem::exists(converted, ec)) {
            cleanup();
            if (error_out) {
                *error_out = "LibreOffice (soffice) no disponible para miniaturas PPTX; usando seguimiento por teclas.";
            }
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
