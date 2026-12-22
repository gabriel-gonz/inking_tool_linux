#pragma once

#include "core/presentation_session.hpp"

#include <filesystem>
#include <string>

namespace mint_ink {

class PresentationExporter {
public:
    /**
     * @brief Exports all per-page annotations into a copy of the .pdf, .pptx or .pptm file.
     */
    [[nodiscard]] static bool export_annotated(const PresentationSession& session,
                                               std::filesystem::path* out_path = nullptr,
                                               std::string* error_out = nullptr);
};

}  // namespace mint_ink
