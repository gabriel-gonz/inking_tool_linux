#pragma once

#include "core/presentation_session.hpp"

#include <string>

namespace mint_ink {

// Inserta las anotaciones en la presentación abierta y solicita a PowerPoint
// que guarde el documento. Requiere una ventana PowerPoint previamente validada.
[[nodiscard]] bool save_open_powerpoint_annotations(
    const PresentationSession& session,
    std::string* error_out = nullptr);

}  // namespace mint_ink
