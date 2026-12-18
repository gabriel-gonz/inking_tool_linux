#pragma once

#include "core/presentation_session.hpp"
#include "core/types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

// Instantánea independiente de la API de la aplicación anfitriona.
// active_slide_number es 1-based; slide_ids conserva el orden actual del host.
struct PresentationSnapshot {
    FocusedApp application{FocusedApp::OTHER};
    DetectedDocument document{};
    int active_slide_number{0};
    int total_slides{0};
    std::vector<std::string> slide_ids;

    [[nodiscard]] bool has_valid_slide_selection() const noexcept;
    [[nodiscard]] bool has_stable_slide_identities() const noexcept;
};

struct PresentationAdapterCapabilities {
    bool can_inspect_active_slide{false};
    bool provides_stable_slide_ids{false};
    bool can_save_document{false};
};

// Strategy: cada aplicación concreta implementará este contrato sin introducir
// dependencias de PowerPoint/UNO/ONLYOFFICE en el núcleo multiplataforma.
class IPresentationAdapter {
public:
    virtual ~IPresentationAdapter() = default;

    [[nodiscard]] virtual FocusedApp application() const noexcept = 0;
    [[nodiscard]] virtual PresentationAdapterCapabilities capabilities() const noexcept = 0;

    // Devuelve nullopt si no se puede confirmar de forma fiable el documento
    // o la selección actual. Nunca debe adivinar la diapositiva por el título.
    [[nodiscard]] virtual std::optional<PresentationSnapshot> inspect() = 0;

    // La implementación debe devolver false si el host no confirma el guardado.
    virtual bool save(const DetectedDocument& document, std::string* error_out = nullptr) = 0;
};

// Resolver de estrategias. La detección de ventana decide FocusedApp; este
// registro selecciona el adaptador correspondiente sin acoplar el controller.
class PresentationAdapterRegistry {
public:
    void register_adapter(IPresentationAdapter& adapter);
    [[nodiscard]] IPresentationAdapter* find(FocusedApp application) const noexcept;

private:
    std::vector<IPresentationAdapter*> adapters_;
};

}  // namespace mint_ink
