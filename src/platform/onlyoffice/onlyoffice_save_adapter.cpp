#include "platform/onlyoffice/onlyoffice_save_adapter.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>

#include <glib.h>

namespace mint_ink {
namespace {

struct FileState {
    std::uintmax_t size{0};
    std::filesystem::file_time_type modified{};
    bool valid{false};

    friend bool operator==(const FileState& a, const FileState& b) {
        return a.valid && b.valid && a.size == b.size && a.modified == b.modified;
    }
};

FileState inspect_file(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return {};
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size < 4) return {};
    const auto modified = std::filesystem::last_write_time(path, ec);
    if (ec) return {};
    return {size, modified, true};
}

bool has_zip_signature(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::array<unsigned char, 4> signature{};
    if (!input.read(reinterpret_cast<char*>(signature.data()), signature.size())) return false;
    // A PPTX is an OPC ZIP package. These are the valid local-file,
    // empty-archive and spanning signatures accepted at the start of a ZIP.
    return signature == std::array<unsigned char, 4>{'P', 'K', 0x03, 0x04} ||
           signature == std::array<unsigned char, 4>{'P', 'K', 0x05, 0x06} ||
           signature == std::array<unsigned char, 4>{'P', 'K', 0x07, 0x08};
}

int inspect_pptx_slide_count(const std::filesystem::path& path) {
    // Use Python's standard ZIP/XML readers so the count follows the actual
    // presentation.xml relationship list, not slide*.xml filenames.
    static constexpr const char* kInspectScript =
        "import sys, zipfile, xml.etree.ElementTree as ET\n"
        "with zipfile.ZipFile(sys.argv[1], 'r') as z:\n"
        " root = ET.fromstring(z.read('ppt/presentation.xml'))\n"
        " ns = '{http://schemas.openxmlformats.org/presentationml/2006/main}'\n"
        " ids = root.find(ns + 'sldIdLst')\n"
        " print(len(list(ids)) if ids is not None else -1)\n";

    std::string path_arg = path.string();
    gchar* argv[] = {
        const_cast<gchar*>("python3"),
        const_cast<gchar*>("-c"),
        const_cast<gchar*>(kInspectScript),
        path_arg.data(),
        nullptr
    };
    gchar* stdout_text = nullptr;
    gchar* stderr_text = nullptr;
    gint wait_status = 0;
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
        &stdout_text, &stderr_text, &wait_status, &error);

    int count = -1;
    if (spawned && g_spawn_check_wait_status(wait_status, &error)) {
        try {
            count = std::stoi(stdout_text ? stdout_text : "");
        } catch (...) {
            count = -1;
        }
    }
    if (stdout_text) g_free(stdout_text);
    if (stderr_text) g_free(stderr_text);
    if (error) g_error_free(error);
    return count;
}

}  // namespace

OnlyOfficeSaveAdapter::Result OnlyOfficeSaveAdapter::request_save_and_wait(
    const std::string& expected_pptx,
    const std::function<void()>& send_save_shortcut,
    int expected_slide_count,
    std::chrono::milliseconds timeout,
    const std::function<void()>& pause) {
    if (expected_pptx.empty()) {
        return {false, false, "ONLYOFFICE no tiene una ruta PPTX confirmada."};
    }
    if (!send_save_shortcut) {
        return {false, false, "No se proporcionó la acción para solicitar el guardado nativo."};
    }
    if (expected_slide_count <= 0) {
        return {false, false, "ONLYOFFICE no proporcionó una cantidad válida de diapositivas."};
    }

    const std::filesystem::path target(expected_pptx);
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(target, ec);
    if (ec || !std::filesystem::is_regular_file(canonical, ec) || ec) {
        return {false, false, "El PPTX activo de ONLYOFFICE no existe o no es accesible."};
    }
    if (!has_zip_signature(canonical)) {
        return {false, false, "El archivo activo no tiene una firma ZIP válida de PPTX."};
    }

    const FileState before = inspect_file(canonical);
    if (!before.valid) {
        return {false, false, "No se pudo inspeccionar el PPTX antes de solicitar el guardado."};
    }

    send_save_shortcut();

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    FileState previous = inspect_file(canonical);
    int stable_samples = 0;
    int observed_slide_count = -1;
    bool changed = false;

    while (std::chrono::steady_clock::now() < deadline) {
        // `pause` permite a quien llama atender su interfaz mientras espera.
        if (pause) {
            pause();
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        const FileState current = inspect_file(canonical);
        if (!current.valid) {
            stable_samples = 0;
            continue;
        }
        changed = changed || !(current == before);
        if (current == previous) {
            ++stable_samples;
        } else {
            stable_samples = 0;
        }
        previous = current;

        if (stable_samples >= 3 && has_zip_signature(canonical)) {
            observed_slide_count = inspect_pptx_slide_count(canonical);
            if (observed_slide_count == expected_slide_count) {
                return {true, changed,
                        "El PPTX en disco está estable y contiene " +
                            std::to_string(observed_slide_count) + " diapositivas. " +
                        (changed ? "Se detectó un cambio en el archivo." :
                                   "No se detectó un cambio en el archivo; ONLYOFFICE no expone aquí su estado de guardado.")};
            }
            // A stable but stale file is not sufficient: ONLYOFFICE may still
            // be finishing its native save or the shortcut may not have reached it.
            // Keep waiting until the on-disk slide sequence matches the editor.
        }
    }

    std::string reason;
    if (observed_slide_count >= 0) {
        reason = "El PPTX en disco conserva " + std::to_string(observed_slide_count) +
                 " diapositivas, pero ONLYOFFICE informa " +
                 std::to_string(expected_slide_count) + ". ";
    } else {
        reason = "No se pudo leer la secuencia de diapositivas del PPTX en disco. ";
    }
    return {false, changed,
            reason + "No se inyectaron los trazos. Guarda la presentación en ONLYOFFICE "
                     "y vuelve a intentarlo."};
}

}  // namespace mint_ink
