#pragma once

#include <string_view>

namespace mint_ink {

// Orígenes aceptados por el puente local del complemento de ONLYOFFICE.
// Desktop Editors (comprobado en 10.0.0, Flatpak) carga el complemento desde
// disco y envía «file://»; «null» es el de un iframe con origen opaco.
// Ninguna página web servida por http(s) puede presentar «file://».
[[nodiscard]] inline bool is_trusted_plugin_origin(std::string_view origin) {
    return origin == "file://" || origin == "null";
}

}  // namespace mint_ink
