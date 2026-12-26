#pragma once

#ifndef _WIN32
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
    using SaveResult = OnlyOfficeSaveAdapter::Result;

    OnlyOfficeAdapter() = default;
    ~OnlyOfficeAdapter() = default;

    OnlyOfficeAdapter(const OnlyOfficeAdapter&) = delete;
    OnlyOfficeAdapter& operator=(const OnlyOfficeAdapter&) = delete;

    [[nodiscard]] bool start(SlideChangedHandler handler);
    void stop();

    [[nodiscard]] static SaveResult request_save_and_wait(
        const std::string& expected_pptx,
        const std::function<void()>& send_save_shortcut,
        int expected_slide_count,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{8000});

private:
    OnlyOfficePluginBridge plugin_bridge_;
};

}  // namespace mint_ink
#endif
