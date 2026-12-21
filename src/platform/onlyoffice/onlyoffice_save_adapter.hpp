#pragma once

#include <chrono>
#include <functional>
#include <string>

namespace mint_ink {

/**
 * Coordinates a native save request for ONLYOFFICE Desktop Editors.
 *
 * Unlike DeckCraft, ONLYOFFICE does not expose a supported local API that
 * reports the document's dirty state. This adapter therefore sends the
 * application's normal Save shortcut and verifies that the target PPTX is
 * readable and its on-disk metadata has settled. It deliberately does not
 * claim that the editor acknowledged the save.
 */
class OnlyOfficeSaveAdapter {
public:
    struct Result {
        bool success{false};
        bool file_changed{false};
        std::string message;
    };

    [[nodiscard]] static Result request_save_and_wait(
        const std::string& expected_pptx,
        const std::function<void()>& send_save_shortcut,
        int expected_slide_count,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{8000});
};

}  // namespace mint_ink
