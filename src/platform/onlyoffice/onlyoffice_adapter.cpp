#include "platform/onlyoffice/onlyoffice_adapter.hpp"

#ifndef _WIN32

#include <utility>

namespace mint_ink {

bool OnlyOfficeAdapter::start(SlideChangedHandler handler) {
    return plugin_bridge_.start(std::move(handler));
}

void OnlyOfficeAdapter::stop() {
    plugin_bridge_.stop();
}

OnlyOfficeAdapter::SaveResult OnlyOfficeAdapter::request_save_and_wait(
    const std::string& expected_pptx,
    const std::function<void()>& send_save_shortcut,
    int expected_slide_count,
    std::chrono::milliseconds timeout) {
    return OnlyOfficeSaveAdapter::request_save_and_wait(
        expected_pptx, send_save_shortcut, expected_slide_count, timeout);
}

}  // namespace mint_ink
#endif
