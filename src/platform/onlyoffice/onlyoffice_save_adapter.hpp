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
 * application's normal Save shortcut and waits until the PPTX on disk is
 * stable and its presentation.xml contains the same number of slides as the
 * editor currently reports. This is a consistency check, not a native save
 * acknowledgement: ONLYOFFICE exposes no supported dirty-state/acknowledgement
 * API here. A stable unchanged file can still contain older edits when the
 * Save shortcut was not delivered, so callers must not interpret success as
 * proof that every pending editor change reached disk.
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
        std::chrono::milliseconds timeout = std::chrono::milliseconds{8000},
        const std::function<void()>& pause = {});
};

}  // namespace mint_ink
