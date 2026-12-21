#include "platform/onlyoffice/onlyoffice_save_adapter.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <utility>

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

}  // namespace

OnlyOfficeSaveAdapter::Result OnlyOfficeSaveAdapter::request_save_and_wait(
    const std::string& expected_pptx,
    const std::function<void()>& send_save_shortcut,
    std::chrono::milliseconds timeout) {
    if (expected_pptx.empty()) {
        return {false, false, "ONLYOFFICE no tiene una ruta PPTX confirmada."};
    }
    if (!send_save_shortcut) {
        return {false, false, "No se proporcionó la acción para solicitar el guardado nativo."};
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
    bool changed = false;

    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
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
            return {true, changed,
                    changed
                        ? "ONLYOFFICE solicitó guardar y el PPTX quedó estable en disco."
                        : "El PPTX ya estaba estable en disco después de enviar Ctrl+S. "
                          "ONLYOFFICE no ofrece confirmación local del estado dirty."};
        }
    }

    return {false, changed,
            "No se pudo confirmar que el PPTX de ONLYOFFICE quedara estable en disco. "
            "No se inyectaron los trazos de esta sesión."};
}

}  // namespace mint_ink
