#pragma once

#include "core/slide_rect.hpp"
#include "export/ink_layer_files.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * @brief Native slide state reported by the active DeckCraft document.
 *
 * The adapter is the only layer that exposes DeckCraft's control/CLI contract
 * to the presentation coordinator. The returned page number is 1-based.
 */
struct DeckCraftSlideSelection {
    int page_number{0};
    int total_pages{0};
    std::vector<std::string> slide_ids;
    bool presenting{false};
    double slide_aspect{0.0};
    // Diapositiva en la vista de edición, como fracción de la ventana.
    std::optional<SlideRect> slide_in_window;
};

/**
 * @brief DeckCraft-specific presentation host boundary.
 *
 * Owns DeckCraft's CLI transport, JSON response parsing, active-document
 * validation, slide selection, and native-save coordination. The coordinator
 * consumes only this editor-neutral selection value; slide identity policy
 * remains in PresentationSession and SlideIdentityReconciler.
 */
class DeckCraftAdapter {
public:
    [[nodiscard]] static std::optional<std::string> detect_active_pptx();

    // std::nullopt si DeckCraft no responde.
    [[nodiscard]] static std::optional<bool> is_document_open(const std::string& path);

    [[nodiscard]] static bool is_presenting();

    [[nodiscard]] static bool query_selection(
        const std::string& expected_path,
        DeckCraftSlideSelection& selection);

    /**
     * @brief Inserta las capas en la presentación abierta y la guarda.
     *
     * Todo o nada: si falla la inserción o DeckCraft no confirma el guardado,
     * se retira lo insertado para que los trazos no queden duplicados.
     */
    [[nodiscard]] static bool insert_ink_and_save(
        const std::string& expected_path,
        const std::vector<InkLayer>& layers,
        std::string* error_out = nullptr);
};

}  // namespace mint_ink
