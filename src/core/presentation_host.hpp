#pragma once

#include "core/types.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace mint_ink {

// Política compartida para reconocer el editor a partir de metadatos de ventana.
// La lectura de títulos/clases y las APIs del sistema siguen siendo responsabilidad
// de cada detector de plataforma.
[[nodiscard]] inline FocusedApp identify_presentation_host(
    std::string_view title, std::string_view window_class) {
    auto contains = [](std::string_view value, std::string_view token) {
        std::string normalized(value);
        std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return normalized.find(token) != std::string::npos;
    };

    if (contains(title, "deckcraft") || contains(window_class, "deckcraft")) {
        return FocusedApp::DECKCRAFT;
    }
    if (contains(title, "onlyoffice") || contains(title, "desktopeditors") ||
        contains(window_class, "onlyoffice") || contains(window_class, "desktopeditors")) {
        return FocusedApp::ONLYOFFICE;
    }
    if (contains(title, "libreoffice impress") ||
        contains(window_class, "libreoffice-impress") ||
        contains(window_class, "impress")) {
        return FocusedApp::LIBREOFFICE_IMPRESS;
    }
    if (contains(title, "powerpoint") || contains(title, "powerpnt") ||
        contains(window_class, "powerpoint") || contains(window_class, "powerpnt")) {
        return FocusedApp::POWERPOINT;
    }
    return FocusedApp::OTHER;
}

// Clasificación completa del foco. WordCraft no es un anfitrión de
// presentaciones, pero requiere una identidad propia para el comando «Nueva página».
[[nodiscard]] inline FocusedApp identify_focused_app(
    std::string_view title, std::string_view window_class) {
    auto contains = [](std::string_view value, std::string_view token) {
        std::string normalized(value);
        std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return normalized.find(token) != std::string::npos;
    };
    if (contains(title, "wordcraft") || contains(window_class, "wordcraft")) {
        return FocusedApp::WORDCRAFT;
    }
    return identify_presentation_host(title, window_class);
}

[[nodiscard]] inline bool is_known_presentation_host(
    std::string_view title, std::string_view window_class) {
    return identify_presentation_host(title, window_class) != FocusedApp::OTHER;
}

}  // namespace mint_ink
