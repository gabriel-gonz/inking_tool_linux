#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mint_ink {

inline constexpr std::size_t kMaxPointsPerStroke = 10000;
inline constexpr std::size_t kMaxUndoStrokes = 200;
inline constexpr int64_t kLaserDecayMs = 450;
inline constexpr double kEraserHitDistancePx = 10.0;
inline constexpr double kCursorHaloRadiusPx = 28.0;

enum class ToolType {
    PASSTHROUGH,
    LASER,
    PEN,
    HIGHLIGHTER,
    ERASER_STROKE,
    // Halo que sigue al puntero sin capturar los clics.
    CURSOR_HIGHLIGHT
};

enum class BackdropMode {
    TRANSPARENT,
    BLACK,
    WHITE
};

enum class TimerMode {
    STOPWATCH,
    COUNTDOWN
};

enum class TimerStatus {
    IDLE,
    RUNNING,
    PAUSED,
    WARNING,
    EXPIRED_OVERTIME
};

enum class Orientation {
    HORIZONTAL,
    VERTICAL
};

/**
 * @brief Aplicaciones con atajos propios para crear diapositivas o páginas.
 *
 * La barra elige la combinación según la ventana que tiene el foco para no
 * enviar Ctrl+M a una app que lo interpreta como otra acción.
 */
enum class FocusedApp {
    OTHER,
    DECKCRAFT,
    WORDCRAFT,
    POWERPOINT,
    ONLYOFFICE,
    LIBREOFFICE_IMPRESS
};

/**
 * @brief Indica si la aplicación enfocada admite el modo presentación (F5).
 */
[[nodiscard]] constexpr bool supports_presentation_mode(FocusedApp app) noexcept {
    return app == FocusedApp::DECKCRAFT ||
           app == FocusedApp::POWERPOINT ||
           app == FocusedApp::ONLYOFFICE ||
           app == FocusedApp::LIBREOFFICE_IMPRESS;
}

/**
 * @brief Devuelve el atajo de teclado para iniciar el modo presentación.
 *
 * OnlyOffice usa Ctrl+F5 para iniciar desde la primera diapositiva y no
 * dispone de atajo para iniciar desde la diapositiva actual.
 */
[[nodiscard]] constexpr const char* presentation_start_shortcut(
    FocusedApp app, bool from_current_slide) noexcept {
    if (app == FocusedApp::ONLYOFFICE) return "Control+F5";
    return from_current_slide ? "Shift+F5" : "F5";
}

/**
 * @brief Avances de diapositiva necesarios tras iniciar la presentación.
 *
 * OnlyOffice no tiene atajo "desde la diapositiva actual", así que siempre se
 * inicia desde la primera con Ctrl+F5 y hay que avanzar hasta la página destino.
 * El resto de aplicaciones usan Shift+F5 y no necesitan avances.
 */
[[nodiscard]] constexpr int presentation_navigation_steps(
    FocusedApp app, int target_page) noexcept {
    if (app != FocusedApp::ONLYOFFICE) return 0;
    return target_page > 1 ? target_page - 1 : 0;
}

struct BoundingBox {
    double min_x{0.0};
    double min_y{0.0};
    double max_x{0.0};
    double max_y{0.0};

    [[nodiscard]] bool intersects_expanded(const BoundingBox& other, double margin) const noexcept;
};

struct StrokePoint {
    double x{0.0};
    double y{0.0};
    double pressure{1.0};
    int64_t timestamp_ms{0};
};

struct VectorStroke {
    std::string id;
    ToolType tool{ToolType::PEN};
    std::string color_hex{"#FF0000"};
    double opacity{1.0};
    double base_width_px{4.0};
    std::vector<StrokePoint> points;
    BoundingBox bounding_box{};
};

struct LaserPoint {
    double x{0.0};
    double y{0.0};
    int64_t timestamp_ms{0};
};

struct CursorPosition {
    double x{0.0};
    double y{0.0};

    bool operator==(const CursorPosition&) const = default;
};

struct HotkeyConfig {
    std::string toggle_overlay{"Control+Alt+D"};
    std::string tool_passthrough{"Control+Alt+P"};
    std::string tool_pen{"Control+P"};
    std::string tool_highlighter{"Control+I"};
    std::string tool_laser{"Control+L"};
    std::string tool_eraser{"Control+E"};
    std::string clear_canvas{"E"};
    std::string undo{"Control+Z"};
    std::string redo{"Control+Y"};
    std::string timer_toggle_start_pause{"Control+Alt+T"};
    std::string timer_reset{"Control+Alt+R"};
};

struct ToolsConfig {
    std::vector<std::string> palette{
        "#FF0000", "#2563EB", "#16A34A", "#FACC15", "#F97316", "#FFFFFF", "#111827"
    };
    double pen_width_px{4.0};
    double highlighter_width_px{18.0};
    double highlighter_opacity{0.35};
    bool pressure_sensitivity{true};
};

struct TimerConfig {
    TimerMode default_mode{TimerMode::STOPWATCH};
    uint32_t default_countdown_sec{900};
    uint32_t warning_threshold_pct{80};
    bool show_overtime{true};
    bool visible_in_toolbar{true};
};

struct UiConfig {
    int toolbar_x{120};
    int toolbar_y{120};
    bool auto_hide_toolbar{false};
    Orientation orientation{Orientation::HORIZONTAL};
    bool collapsed{false};
    // Empty means "automatic": <OS Pictures>/Mint Ink Toolbar (localized folder).
    std::string export_directory{};
};

struct AppConfig {
    std::string version{"1.2.0"};
    HotkeyConfig hotkeys{};
    ToolsConfig tools{};
    TimerConfig timer{};
    UiConfig ui{};
};

[[nodiscard]] std::string to_string(ToolType tool);
[[nodiscard]] std::optional<ToolType> tool_from_string(std::string_view s);

[[nodiscard]] std::string to_string(BackdropMode mode);
[[nodiscard]] std::optional<BackdropMode> backdrop_from_string(std::string_view s);

[[nodiscard]] std::string to_string(TimerMode mode);
[[nodiscard]] std::optional<TimerMode> timer_mode_from_string(std::string_view s);

[[nodiscard]] std::string to_string(TimerStatus status);
[[nodiscard]] std::string to_string(Orientation orientation);
[[nodiscard]] Orientation orientation_from_string(std::string_view s);

[[nodiscard]] bool is_valid_hex_color(std::string_view hex);

}  // namespace mint_ink
