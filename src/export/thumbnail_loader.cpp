#include "export/thumbnail_loader.hpp"

#ifdef _WIN32
#include "platform/win32/win32_powerpoint_exporter.hpp"
#endif

#include <cairo/cairo.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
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
        "/usr/bin/x2t"
    };

    // Resolver la ubicación real de la instalación Flatpak (puede variar por
    // arquitectura, rama y commit). El binario se localizará en el host, pero
    // se ejecutará dentro del sandbox.
    {
        FILE* pipe = ::popen(
            "flatpak info --show-location org.onlyoffice.desktopeditors 2>/dev/null",
            "r");
        if (pipe) {
            char buffer[4096] = {};
            std::string location;
            while (std::fgets(buffer, sizeof(buffer), pipe)) {
                location += buffer;
            }
            ::pclose(pipe);
            while (!location.empty() &&
                   (location.back() == '\n' || location.back() == '\r')) {
                location.pop_back();
            }
            if (!location.empty()) {
                candidates.emplace_back(
                    std::filesystem::path(location) /
                    "files/bin/opt/onlyoffice/desktopeditors/converter/x2t");
            }
        }
    }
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

std::string xml_escape(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '&': escaped += "&amp;"; break;
            case '<': escaped += "&lt;"; break;
            case '>': escaped += "&gt;"; break;
            case '"': escaped += "&quot;"; break;
            case '\'': escaped += "&apos;"; break;
            default: escaped += c; break;
        }
    }
    return escaped;
}

std::filesystem::path find_onlyoffice_allfonts(const std::filesystem::path& x2t) {
    std::vector<std::filesystem::path> candidates;
#ifdef _WIN32
    if (const char* local_app_data = std::getenv("LOCALAPPDATA")) {
        candidates.emplace_back(std::filesystem::path(local_app_data) /
                                "ONLYOFFICE/DesktopEditors/data/fonts/AllFonts.js");
    }
#else
    if (const char* xdg_data_home = std::getenv("XDG_DATA_HOME")) {
        candidates.emplace_back(std::filesystem::path(xdg_data_home) /
                                "onlyoffice/desktopeditors/data/fonts/AllFonts.js");
    }
    if (const char* home = std::getenv("HOME")) {
        candidates.emplace_back(std::filesystem::path(home) /
                                ".local/share/onlyoffice/desktopeditors/data/fonts/AllFonts.js");
        candidates.emplace_back(std::filesystem::path(home) /
                                ".var/app/org.onlyoffice.desktopeditors/data/onlyoffice/"
                                "desktopeditors/data/fonts/AllFonts.js");
    }
#endif

    // Algunos paquetes distribuyen el catálogo junto a los recursos del editor.
    const auto desktop_editors_dir = x2t.parent_path().parent_path();
    candidates.emplace_back(desktop_editors_dir /
                            "data/fonts/AllFonts.js");

    std::error_code ec;
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
        ec.clear();
    }
    return {};
}

std::string read_diagnostic_log(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) return {};
    std::ostringstream contents;
    contents << input.rdbuf();
    std::string result = contents.str();
    constexpr std::size_t max_log_size = 2000;
    if (result.size() > max_log_size) {
        result = result.substr(result.size() - max_log_size);
        result = "[... salida anterior omitida ...]\n" + result;
    }
    return result;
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

    // El motor DoctRenderer necesita el catálogo de fuentes y los temas de SDKJS.
    // AllFonts.js se genera/actualiza en el directorio de datos del usuario.
    const auto all_fonts = find_onlyoffice_allfonts(x2t);
    if (all_fonts.empty()) {
        if (error_out) {
            *error_out = "No se encontró AllFonts.js en los datos de ONLYOFFICE. "
                         "Se buscó en XDG_DATA_HOME/HOME y junto a la instalación.";
        }
        return false;
    }
    const auto font_dir = all_fonts.parent_path();
    const auto desktop_editors_dir = x2t.parent_path().parent_path();
    const auto theme_dir = desktop_editors_dir / "editors/sdkjs/slide/themes";
    std::error_code resource_ec;
    if (!std::filesystem::is_directory(theme_dir, resource_ec)) {
        if (error_out) {
            *error_out = "No se encontró el directorio de temas de ONLYOFFICE: " +
                         theme_dir.string();
        }
        return false;
    }

    // x2t no recibe directamente origen y destino: espera un único XML
    // TaskQueueDataConvert con los recursos requeridos por DoctRenderer.
    const auto params_file = output.parent_path() / "x2t_params.xml";
    const auto log_file = output.parent_path() / "x2t.log";
    {
        std::ofstream params(params_file, std::ios::binary | std::ios::trunc);
        if (!params) {
            if (error_out) *error_out = "No se pudo crear el XML de parámetros de x2t.";
            return false;
        }
        params << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
               << "<TaskQueueDataConvert>\n"
               << "  <m_sFileFrom>" << xml_escape(source.string()) << "</m_sFileFrom>\n"
               << "  <m_sFileTo>" << xml_escape(output.string()) << "</m_sFileTo>\n"
               << "  <m_nFormatFrom>129</m_nFormatFrom>\n"
               << "  <m_nFormatTo>513</m_nFormatTo>\n"
               << "  <m_sFontDir>" << xml_escape(font_dir.string()) << "</m_sFontDir>\n"
               << "  <m_sAllFontsPath>" << xml_escape(all_fonts.string()) << "</m_sAllFontsPath>\n"
               << "  <m_sThemeDir>" << xml_escape(theme_dir.string()) << "</m_sThemeDir>\n"
               << "  <m_bIsNoBase64>true</m_bIsNoBase64>\n"
               << "  <m_bDontSaveAdditional>true</m_bDontSaveAdditional>\n"
               << "</TaskQueueDataConvert>\n";
        if (!params.good()) {
            if (error_out) *error_out = "No se pudo escribir el XML de parámetros de x2t.";
            return false;
        }
    }

    const std::string converter_dir = x2t.parent_path().string();
#ifdef _WIN32
    const std::string command =
        "cd /d " + shell_quote(converter_dir) +
        " && set \"PATH=" + converter_dir + ";%PATH%\""
        " && " + shell_quote(x2t.string()) + " " +
        shell_quote(params_file.string()) + " >" +
        shell_quote(log_file.string()) + " 2>&1";
#else
    const std::string flatpak_marker = "/flatpak/app/org.onlyoffice.desktopeditors/";
    const bool is_flatpak = x2t.string().find(flatpak_marker) != std::string::npos;

    std::string command;
    if (is_flatpak) {
        // ONLYOFFICE Flatpak tiene acceso al host y a /tmp. Por ello, el XML
        // y los archivos de entrada/salida conservan sus rutas absolutas del
        // host, mientras que x2t y sus bibliotecas se resuelven en el sandbox.
        constexpr const char* sandbox_converter =
            "/app/bin/opt/onlyoffice/desktopeditors/converter";
        const std::string sandbox_script =
            "cd " + shell_quote(sandbox_converter) +
            " && LD_LIBRARY_PATH=" + shell_quote(sandbox_converter) +
            " PATH=" + shell_quote(sandbox_converter) + ":\"$PATH\" " +
            "./x2t \"$1\" > \"$2\" 2>&1";
        command =
            "flatpak run --command=sh org.onlyoffice.desktopeditors -c " +
            shell_quote(sandbox_script) + " mint-ink-x2t " +
            shell_quote(params_file.string()) + " " +
            shell_quote(log_file.string());
    } else {
        command =
            "cd " + shell_quote(converter_dir) +
            " && LD_LIBRARY_PATH=" + shell_quote(converter_dir) +
            " PATH=" + shell_quote(converter_dir) + ":\"$PATH\" " +
            shell_quote(x2t.string()) + " " +
            shell_quote(params_file.string()) +
            " >" + shell_quote(log_file.string()) + " 2>&1";
    }
#endif

    const int rc = std::system(command.c_str());
    std::error_code ec;
    const bool output_exists = std::filesystem::is_regular_file(output, ec);
    const bool output_nonempty = output_exists &&
                                 std::filesystem::file_size(output, ec) > 0;
    if (rc != 0 || !output_nonempty) {
        if (error_out) {
            *error_out = "x2t no pudo convertir la presentación OOXML a PDF. Estado del proceso: " +
                         std::to_string(rc) + ".";
            const std::string diagnostic = read_diagnostic_log(log_file);
            if (!diagnostic.empty()) {
                *error_out += "\nSalida de x2t:\n" + diagnostic;
            } else {
                *error_out += "\nEl conversor no proporcionó información adicional.";
            }
        }
        return false;
    }
    return true;
}

bool read_pptx_slide_count_from_ooxml(const std::filesystem::path& pptx,
                                     const std::filesystem::path& temp_dir,
                                     std::size_t& count,
                                     std::string* error_out) {
    // Lee el orden real de p:sldId en presentation.xml y resuelve cada r:id
    // contra presentation.xml.rels. El script se ejecuta desde archivo para
    // evitar problemas de comillas/newlines de Python -c en cmd.exe.
    const std::string script =
        "import posixpath,sys,zipfile,xml.etree.ElementTree as ET\n"
        "p=sys.argv[1]\n"
        "with zipfile.ZipFile(p,'r') as z:\n"
        " names=set(z.namelist())\n"
        " pres=ET.fromstring(z.read('ppt/presentation.xml'))\n"
        " rels=ET.fromstring(z.read('ppt/_rels/presentation.xml.rels'))\n"
        " P='{http://schemas.openxmlformats.org/presentationml/2006/main}'\n"
        " R='{http://schemas.openxmlformats.org/officeDocument/2006/relationships}'\n"
        " PKG='{http://schemas.openxmlformats.org/package/2006/relationships}'\n"
        " mapping={e.attrib['Id']:e.attrib['Target'] for e in rels.findall(PKG+'Relationship')}\n"
        " slides=pres.find(P+'sldIdLst')\n"
        " ids=[] if slides is None else list(slides.findall(P+'sldId'))\n"
        " if not ids: raise ValueError('presentation.xml no contiene p:sldId')\n"
        " for s in ids:\n"
        "  rid=s.attrib.get(R+'id')\n"
        "  target=mapping.get(rid)\n"
        "  if not target: raise ValueError('relación de diapositiva ausente: '+str(rid))\n"
        "  path=posixpath.normpath(target.lstrip('/') if target.startswith('/') else posixpath.join('ppt',target))\n"
        "  if path not in names: raise ValueError('no existe el destino OOXML: '+path)\n"
        " print(len(ids))\n";

    const auto script_file = temp_dir / "read_pptx_slide_count.py";
    const auto count_file = temp_dir / "pptx_slide_count.txt";
    const auto log_file = temp_dir / "pptx_slide_count.log";
    {
        std::ofstream output(script_file, std::ios::binary | std::ios::trunc);
        if (!output || !(output << script)) {
            if (error_out) *error_out = "No se pudo crear el script para leer la secuencia OOXML.";
            return false;
        }
    }

#ifdef _WIN32
    const std::string python_bin = "python";
#else
    const std::string python_bin = "python3";
#endif
    const std::string command =
        python_bin + " " + shell_quote(script_file.string()) + " " +
        shell_quote(pptx.string()) + " > " + shell_quote(count_file.string()) +
        " 2> " + shell_quote(log_file.string());
    const int rc = std::system(command.c_str());
    std::ifstream input(count_file);
    if (rc != 0 || !(input >> count) || count == 0) {
        if (error_out) {
            *error_out = "No se pudo leer la secuencia OOXML de diapositivas "
                         "(ppt/presentation.xml y sus relaciones). Estado del proceso: " +
                         std::to_string(rc) + ".";
            const std::string diagnostic = read_diagnostic_log(log_file);
            if (!diagnostic.empty()) {
                *error_out += "\nDiagnóstico Python:\n" + diagnostic;
            } else {
                *error_out += "\nEl proceso Python no generó un diagnóstico adicional.";
            }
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
    std::vector<std::filesystem::path> png_files;
    bool thumbnails_exported_directly = false;
    std::size_t expected_presentation_slides = 0;
    const bool is_ooxml_presentation =
        doc.format == DocumentFormat::PPTX || doc.format == DocumentFormat::PPTM;
    if (is_ooxml_presentation) {
        std::string sequence_error;
        if (!read_pptx_slide_count_from_ooxml(
                doc.file_path, tmp_dir, expected_presentation_slides, &sequence_error)) {
            cleanup();
            if (error_out) *error_out = sequence_error;
            return false;
        }

        const std::filesystem::path converted =
            tmp_dir / (std::filesystem::path(doc.file_path).stem().string() + ".pdf");
        std::string conversion_error;
#ifdef _WIN32
        // Preferir PNG por diapositiva evita depender de pdftoppm en Windows.
        std::string powerpoint_png_error;
        thumbnails_exported_directly =
            export_open_powerpoint_presentation_to_pngs(
                doc.file_path, tmp_dir, expected_presentation_slides,
                &powerpoint_png_error);
        if (!thumbnails_exported_directly) {
            // Descartar cualquier PNG parcial antes de probar el renderer alternativo.
            std::error_code partial_ec;
            for (const auto& entry : std::filesystem::directory_iterator(tmp_dir, partial_ec)) {
                if (partial_ec) break;
                if (entry.path().extension() == ".png") {
                    std::filesystem::remove(entry.path(), partial_ec);
                    partial_ec.clear();
                }
            }
            // Mantener la ruta PDF como alternativa si COM no puede exportar PNG.
            if (!export_open_powerpoint_presentation_to_pdf(
                    doc.file_path, converted, &conversion_error)) {
                const std::string powerpoint_pdf_error = conversion_error;
                conversion_error.clear();
                if (!convert_pptx_with_onlyoffice_x2t(
                        doc.file_path, converted, &conversion_error)) {
                    cleanup();
                    if (error_out) {
                        *error_out = "PowerPoint no pudo exportar diapositivas a PNG (" +
                                     powerpoint_png_error + "), tampoco a PDF (" +
                                     powerpoint_pdf_error + "), y ONLYOFFICE x2t falló (" +
                                     conversion_error + ").";
                    }
                    return false;
                }
            }
        }
#else
        if (!convert_pptx_with_onlyoffice_x2t(
                doc.file_path, converted, &conversion_error)) {
            cleanup();
            if (error_out) *error_out = conversion_error;
            return false;
        }
#endif
        pdf_path = converted;
    }

    if (!thumbnails_exported_directly) {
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
    }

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

    if (is_ooxml_presentation &&
        out_thumbs.size() != expected_presentation_slides) {
        const std::size_t rendered_count = out_thumbs.size();
        out_thumbs.clear();
        cleanup();
        if (error_out) {
            *error_out = "La secuencia OOXML contiene " +
                         std::to_string(expected_presentation_slides) +
                         " diapositivas, pero se generaron " +
                         std::to_string(rendered_count) +
                         " miniaturas. Se canceló la sincronización para no "
                         "asignar trazos a páginas incorrectas.";
        }
        return false;
    }

    cleanup();
    if (out_thumbs.empty()) {
        if (error_out) *error_out = "No se generaron miniaturas del documento.";
        return false;
    }
    return true;
}

}  // namespace mint_ink
