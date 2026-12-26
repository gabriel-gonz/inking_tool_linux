#pragma once

#include <gtk/gtk.h>

#include <string>

namespace mint_ink {

enum class SavePromptReason {
    BEFORE_PRESENTATION,
    PRESENTATION_STARTED,  // iniciada desde el teclado o desde el editor
    BEFORE_EXIT,  // Escape o la barra durante la proyección
    AFTER_PRESENTATION,  // salida que no se pudo interceptar
    DOCUMENT_CLOSED,
    QUIT,
    QUIT_DOCUMENT_OPEN  // al salir, con la presentación aún abierta en el editor
};

enum class SavePromptChoice {
    SAVE,
    SKIP,
    CANCEL  // el diálogo se cerró sin elegir
};

// Aviso modal de trazos sin guardar, centrado en `monitor`. No toma el foco, para
// que los atajos que se envían después lleguen a la aplicación anfitriona.
[[nodiscard]] SavePromptChoice show_save_prompt(SavePromptReason reason,
                                                const std::string& document_name,
                                                const GdkRectangle& monitor);

}  // namespace mint_ink
