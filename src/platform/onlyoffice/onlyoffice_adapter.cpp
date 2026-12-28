#include "platform/onlyoffice/onlyoffice_adapter.hpp"

#ifndef _WIN32

#include <glib.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace mint_ink {

bool OnlyOfficeAdapter::start(SlideChangedHandler handler, SlideRectHandler rect_handler) {
    return plugin_bridge_.start(std::move(handler), std::move(rect_handler));
}

void OnlyOfficeAdapter::stop() {
    plugin_bridge_.stop();
}

OnlyOfficeAdapter::InsertResult OnlyOfficeAdapter::insert_ink_and_save(
    const std::string& pptx, const std::vector<InkLayer>& layers,
    const WaitUntil& wait_until, std::string* error_out) {
    using JobState = OnlyOfficePluginBridge::JobState;
    using std::chrono::milliseconds;
    // El latido del complemento llega cada segundo.
    constexpr milliseconds kClaimTimeout{4000};
    constexpr milliseconds kInsertTimeout{15000};
    constexpr milliseconds kFileTimeout{10000};

    const std::filesystem::path path(pptx);
    const std::string title = path.filename().string();
    const std::string id = std::to_string(g_get_real_time());

    nlohmann::json names = nlohmann::json::array();
    nlohmann::json images = nlohmann::json::array();
    for (const auto& layer : layers) {
        std::ifstream input(layer.png, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        if (bytes.empty()) {
            if (error_out) *error_out = "No se pudo leer la imagen de los trazos.";
            return InsertResult::FAILED;
        }
        gchar* encoded = g_base64_encode(
            reinterpret_cast<const guchar*>(bytes.data()), bytes.size());
        images.push_back({{"slideId", layer.slide_id}, {"name", layer.name},
                          {"x", layer.x}, {"y", layer.y},
                          {"width", layer.width}, {"height", layer.height},
                          {"png", std::string("data:image/png;base64,") + encoded}});
        g_free(encoded);
        names.push_back(layer.name);
    }

    auto settled = [&]() {
        const auto state = plugin_bridge_.job_state();
        return state == JobState::SUCCEEDED || state == JobState::FAILED;
    };
    auto roll_back = [&]() {
        if (layers.empty()) return;
        plugin_bridge_.submit_job(
            id + "-undo", title,
            nlohmann::json{{"id", id + "-undo"}, {"action", "remove"}, {"names", names}}.dump());
        (void)wait_until(kClaimTimeout, settled);
        plugin_bridge_.cancel_job();
    };

    std::error_code ec;
    const auto modified_before = std::filesystem::last_write_time(path, ec);
    plugin_bridge_.submit_job(
        id, title,
        nlohmann::json{{"id", id}, {"action", "insert"}, {"layers", images}}.dump());
    if (!wait_until(kClaimTimeout, [&]() {
            return plugin_bridge_.job_state() != JobState::PENDING;
        })) {
        plugin_bridge_.cancel_job();
        return InsertResult::PLUGIN_UNAVAILABLE;
    }

    const bool answered = wait_until(kInsertTimeout, settled);
    const bool inserted = answered && plugin_bridge_.job_state() == JobState::SUCCEEDED;
    const std::string message = plugin_bridge_.job_message();
    plugin_bridge_.cancel_job();
    if (!inserted) {
        roll_back();
        if (error_out) {
            *error_out = message.empty()
                ? "ONLYOFFICE no respondió a la inserción de los trazos." : message;
        }
        return InsertResult::FAILED;
    }
    if (layers.empty()) return InsertResult::SAVED;

    // El editor no confirma el guardado: se comprueba en el propio archivo.
    const bool written = wait_until(kFileTimeout, [&]() {
        std::error_code time_ec;
        const auto modified = std::filesystem::last_write_time(path, time_ec);
        if (time_ec || modified == modified_before) return false;
        return pptx_contains_layers(path, layers);
    });
    if (!written) {
        roll_back();
        if (error_out) *error_out = "ONLYOFFICE no escribió los trazos en el archivo.";
        return InsertResult::FAILED;
    }
    return InsertResult::SAVED;
}

OnlyOfficeAdapter::SaveResult OnlyOfficeAdapter::request_save_and_wait(
    const std::string& expected_pptx,
    const std::function<void()>& send_save_shortcut,
    int expected_slide_count,
    std::chrono::milliseconds timeout,
    const std::function<void()>& pause) {
    return OnlyOfficeSaveAdapter::request_save_and_wait(
        expected_pptx, send_save_shortcut, expected_slide_count, timeout, pause);
}

}  // namespace mint_ink
#endif
