#pragma once

#include "core/ink_layer_plan.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace mint_ink {

// Imagen lista para insertar. La posición es una fracción de la diapositiva,
// así cada editor la convierte a sus propias unidades.
struct InkLayer {
    std::string slide_id;
    std::string name;
    std::filesystem::path png;
    double x{0.0};
    double y{0.0};
    double width{0.0};
    double height{0.0};
};

/**
 * @brief PNG transparentes de las capas, en un directorio temporal propio.
 */
class InkLayerFiles {
public:
    InkLayerFiles() = default;
    ~InkLayerFiles();
    InkLayerFiles(const InkLayerFiles&) = delete;
    InkLayerFiles& operator=(const InkLayerFiles&) = delete;

    [[nodiscard]] bool render(const std::vector<InkLayerPlan>& plans, std::string* error_out);
    [[nodiscard]] const std::vector<InkLayer>& layers() const noexcept { return layers_; }

private:
    std::filesystem::path directory_;
    std::vector<InkLayer> layers_;
};

// Comprueba en el archivo guardado que todas las capas quedaron escritas.
[[nodiscard]] bool pptx_contains_layers(
    const std::filesystem::path& pptx, const std::vector<InkLayer>& layers);

}  // namespace mint_ink
