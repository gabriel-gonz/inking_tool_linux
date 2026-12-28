#pragma once

#ifndef _WIN32
#include "export/ink_layer_files.hpp"
#include "platform/onlyoffice/onlyoffice_plugin_bridge.hpp"
#include "platform/onlyoffice/onlyoffice_save_adapter.hpp"

namespace mint_ink {

/**
 * Single host boundary for ONLYOFFICE integration.
 *
 * This facade composes the plugin event bridge and native save coordinator.
 * Slide identity reconciliation remains in PresentationSession.
 */
class OnlyOfficeAdapter {
public:
    using SlideChangedHandler = OnlyOfficePluginBridge::SlideChangedHandler;
    using SlideRectHandler = OnlyOfficePluginBridge::SlideRectHandler;
    using SaveResult = OnlyOfficeSaveAdapter::Result;

    OnlyOfficeAdapter() = default;
    ~OnlyOfficeAdapter() = default;

    OnlyOfficeAdapter(const OnlyOfficeAdapter&) = delete;
    OnlyOfficeAdapter& operator=(const OnlyOfficeAdapter&) = delete;

    [[nodiscard]] bool start(SlideChangedHandler handler, SlideRectHandler rect_handler);
    void stop();

    enum class InsertResult {
        SAVED,
        // Ningún complemento compatible respondió; el documento no se tocó.
        PLUGIN_UNAVAILABLE,
        FAILED,
    };

    // Ejecuta los eventos pendientes hasta que se cumpla la condición o venza
    // el plazo; el puente recibe las respuestas en el mismo hilo.
    using WaitUntil = std::function<bool(std::chrono::milliseconds,
                                         const std::function<bool()>&)>;

    /**
     * @brief Pide al complemento insertar las capas en la presentación abierta
     * y guardarla, y confirma en el archivo que quedaron escritas.
     *
     * Si algo falla después de insertar, pide retirar lo insertado.
     */
    [[nodiscard]] InsertResult insert_ink_and_save(
        const std::string& pptx,
        const std::vector<InkLayer>& layers,
        const WaitUntil& wait_until,
        std::string* error_out);

    [[nodiscard]] static SaveResult request_save_and_wait(
        const std::string& expected_pptx,
        const std::function<void()>& send_save_shortcut,
        int expected_slide_count,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{8000},
        const std::function<void()>& pause = {});

private:
    OnlyOfficePluginBridge plugin_bridge_;
};

}  // namespace mint_ink
#endif
