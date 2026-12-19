#include "platform/x11/libreoffice_uno_adapter.hpp"

#ifndef _WIN32

#include <glib.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <set>
#include <vector>

namespace mint_ink {
namespace {

std::string canonical_path(const std::string& path) {
    if (path.empty()) return {};
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(path, ec);
    return ec ? std::filesystem::path(path).lexically_normal().string() : canonical.string();
}

void set_error(std::string* out, const std::string& message) {
    if (out) *out = message;
}

}  // namespace

LibreOfficeUnoAdapter::LibreOfficeUnoAdapter(std::string bridge_script, unsigned int port)
    : bridge_script_(std::move(bridge_script)), port_(port) {}

void LibreOfficeUnoAdapter::set_expected_document(const DetectedDocument& document) {
    expected_document_ = document;
}

FocusedApp LibreOfficeUnoAdapter::application() const noexcept {
    return FocusedApp::LIBREOFFICE_IMPRESS;
}

PresentationAdapterCapabilities LibreOfficeUnoAdapter::capabilities() const noexcept {
    return {true, true, true};
}

bool LibreOfficeUnoAdapter::run_bridge(const char* action, const std::string& expected_path,
                                       std::string* stdout_text,
                                       std::string* error_out) const {
    if (bridge_script_.empty() || !g_file_test(bridge_script_.c_str(), G_FILE_TEST_IS_REGULAR)) {
        set_error(error_out, "No se encontró el puente UNO de LibreOffice: " + bridge_script_);
        return false;
    }
    if (expected_path.empty()) {
        set_error(error_out, "El documento de LibreOffice no tiene una ruta local confirmada.");
        return false;
    }

    const std::string port_text = std::to_string(port_);
    gchar* argv[] = {
        const_cast<gchar*>("python3"),
        const_cast<gchar*>(bridge_script_.c_str()),
        const_cast<gchar*>(action),
        const_cast<gchar*>("--expected-path"),
        const_cast<gchar*>(expected_path.c_str()),
        const_cast<gchar*>("--port"),
        const_cast<gchar*>(port_text.c_str()),
        nullptr
    };

    gchar* out = nullptr;
    gchar* err = nullptr;
    gint status = 0;
    GError* spawn_error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
        &out, &err, &status, &spawn_error);

    if (!spawned) {
        const std::string message = spawn_error ? spawn_error->message : "No se pudo ejecutar Python.";
        if (spawn_error) g_error_free(spawn_error);
        g_free(out);
        g_free(err);
        set_error(error_out, message);
        return false;
    }

    const std::string stdout_value = out ? out : "";
    if (stdout_text) *stdout_text = stdout_value;
    std::string stderr_text = err ? err : "";
    g_free(out);
    g_free(err);

    GError* status_error = nullptr;
    const gboolean exited_ok = g_spawn_check_wait_status(status, &status_error);
    if (!exited_ok) {
        std::string message = stderr_text;
        if (!stdout_value.empty()) {
            try {
                const auto response = nlohmann::json::parse(stdout_value);
                if (response.is_object() && response.contains("error") &&
                    response["error"].is_string()) {
                    message = response["error"].get<std::string>();
                }
            } catch (const nlohmann::json::exception&) {
                if (message.empty()) message = stdout_value;
            }
        }
        if (message.empty() && status_error) message = status_error->message;
        if (status_error) g_error_free(status_error);
        set_error(error_out, message.empty() ? "El puente UNO terminó con error." : message);
        return false;
    }
    return true;
}

std::optional<PresentationSnapshot> LibreOfficeUnoAdapter::inspect() {
    last_error_.clear();
    if (!expected_document_.valid() ||
        expected_document_.format != DocumentFormat::PPTX) {
        return std::nullopt;
    }

    std::string output;
    std::string error;
    if (!run_bridge("inspect", expected_document_.file_path, &output, &error)) {
        last_error_ = error.empty() ? "El puente UNO no pudo inspeccionar Impress." : error;
        return std::nullopt;
    }

    try {
        const auto json = nlohmann::json::parse(output);
        if (!json.is_object() || !json.value("ok", false)) {
            last_error_ = json.is_object()
                ? json.value("error", "Respuesta UNO sin confirmación.")
                : "La respuesta UNO no es un objeto JSON.";
            return std::nullopt;
        }
        if (!json.contains("path") || !json["path"].is_string() ||
            canonical_path(json["path"].get<std::string>()) !=
                canonical_path(expected_document_.file_path)) {
            last_error_ = "La ruta del documento devuelta por UNO no coincide con el PPTX detectado.";
            return std::nullopt;
        }

        PresentationSnapshot snapshot;
        snapshot.application = FocusedApp::LIBREOFFICE_IMPRESS;
        snapshot.document = expected_document_;
        snapshot.active_slide_number = json.at("active_slide").get<int>();
        snapshot.total_slides = json.at("total_slides").get<int>();

        const auto& ids = json.at("slide_ids");
        if (!ids.is_array()) return std::nullopt;
        for (const auto& id : ids) {
            if (!id.is_string()) return std::nullopt;
            snapshot.slide_ids.push_back(id.get<std::string>());
        }

        if (!snapshot.has_valid_slide_selection() ||
            !snapshot.has_stable_slide_identities()) {
            last_error_ = "UNO devolvió una selección o identidades de diapositiva inválidas.";
            return std::nullopt;
        }
        return snapshot;
    } catch (const nlohmann::json::exception& ex) {
        last_error_ = std::string("No se pudo interpretar la respuesta UNO: ") + ex.what();
        return std::nullopt;
    }
}

bool LibreOfficeUnoAdapter::save(const DetectedDocument& document, std::string* error_out) {
    if (!document.valid() || document.format != DocumentFormat::PPTX ||
        canonical_path(document.file_path) != canonical_path(expected_document_.file_path)) {
        set_error(error_out, "Se rechazó el guardado: el documento no coincide con el documento activo confirmado.");
        return false;
    }

    std::string output;
    if (!run_bridge("save", document.file_path, &output, error_out)) return false;
    try {
        const auto json = nlohmann::json::parse(output);
        if (json.is_object() && json.value("ok", false)) return true;
        set_error(error_out, json.value("error", "LibreOffice no confirmó el guardado."));
    } catch (const nlohmann::json::exception&) {
        set_error(error_out, "Respuesta inválida del puente UNO al guardar.");
    }
    return false;
}

}  // namespace mint_ink

#endif
