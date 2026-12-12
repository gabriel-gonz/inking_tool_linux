#include "core/config_manager.hpp"

#include <nlohmann/json.hpp>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace mint_ink {

namespace {

template <typename T>
T clamp_value(T val, T lo, T hi) {
    return std::max(lo, std::min(val, hi));
}

void read_string_if_valid(const nlohmann::json& obj, const char* key, std::string& target) {
    if (obj.contains(key) && obj[key].is_string()) {
        const auto s = obj[key].get<std::string>();
        if (!s.empty()) {
            target = s;
        }
    }
}

nlohmann::json to_json(const AppConfig& cfg) {
    return nlohmann::json{
        {"version", cfg.version},
        {"hotkeys", {
            {"toggle_overlay", cfg.hotkeys.toggle_overlay},
            {"tool_passthrough", cfg.hotkeys.tool_passthrough},
            {"tool_pen", cfg.hotkeys.tool_pen},
            {"tool_highlighter", cfg.hotkeys.tool_highlighter},
            {"tool_laser", cfg.hotkeys.tool_laser},
            {"tool_eraser", cfg.hotkeys.tool_eraser},
            {"clear_canvas", cfg.hotkeys.clear_canvas},
            {"undo", cfg.hotkeys.undo},
            {"redo", cfg.hotkeys.redo},
            {"timer_toggle_start_pause", cfg.hotkeys.timer_toggle_start_pause},
            {"timer_reset", cfg.hotkeys.timer_reset},
        }},
        {"tools", {
            {"palette", cfg.tools.palette},
            {"pen_width_px", cfg.tools.pen_width_px},
            {"highlighter_width_px", cfg.tools.highlighter_width_px},
            {"highlighter_opacity", cfg.tools.highlighter_opacity},
            {"pressure_sensitivity", cfg.tools.pressure_sensitivity},
        }},
        {"timer", {
            {"default_mode", to_string(cfg.timer.default_mode)},
            {"default_countdown_sec", cfg.timer.default_countdown_sec},
            {"warning_threshold_pct", cfg.timer.warning_threshold_pct},
            {"show_overtime", cfg.timer.show_overtime},
            {"visible_in_toolbar", cfg.timer.visible_in_toolbar},
        }},
        {"ui", {
            {"toolbar_position", {
                {"x", cfg.ui.toolbar_x},
                {"y", cfg.ui.toolbar_y},
            }},
            {"auto_hide_toolbar", cfg.ui.auto_hide_toolbar},
            {"orientation", to_string(cfg.ui.orientation)},
            {"collapsed", cfg.ui.collapsed},
            {"export_directory", cfg.ui.export_directory},
        }},
    };
}

AppConfig parse_with_defaults(const nlohmann::json& j) {
    AppConfig cfg{};

    if (j.contains("version") && j["version"].is_string()) {
        cfg.version = j["version"].get<std::string>();
    }

    if (j.contains("hotkeys") && j["hotkeys"].is_object()) {
        const auto& hk = j["hotkeys"];
        read_string_if_valid(hk, "toggle_overlay", cfg.hotkeys.toggle_overlay);
        read_string_if_valid(hk, "tool_passthrough", cfg.hotkeys.tool_passthrough);
        read_string_if_valid(hk, "tool_pen", cfg.hotkeys.tool_pen);
        read_string_if_valid(hk, "tool_highlighter", cfg.hotkeys.tool_highlighter);
        read_string_if_valid(hk, "tool_laser", cfg.hotkeys.tool_laser);
        read_string_if_valid(hk, "tool_eraser", cfg.hotkeys.tool_eraser);
        read_string_if_valid(hk, "clear_canvas", cfg.hotkeys.clear_canvas);
        read_string_if_valid(hk, "undo", cfg.hotkeys.undo);
        read_string_if_valid(hk, "redo", cfg.hotkeys.redo);
        read_string_if_valid(hk, "timer_toggle_start_pause", cfg.hotkeys.timer_toggle_start_pause);
        read_string_if_valid(hk, "timer_reset", cfg.hotkeys.timer_reset);
    }

    if (j.contains("tools") && j["tools"].is_object()) {
        const auto& t = j["tools"];
        if (t.contains("palette") && t["palette"].is_array()) {
            std::vector<std::string> valid_colors;
            for (const auto& item : t["palette"]) {
                if (item.is_string()) {
                    const auto c = item.get<std::string>();
                    if (is_valid_hex_color(c)) {
                        valid_colors.push_back(c);
                    }
                }
            }
            if (valid_colors.size() >= 4 && valid_colors.size() <= 12) {
                cfg.tools.palette = std::move(valid_colors);
            }
        }
        if (t.contains("pen_width_px") && t["pen_width_px"].is_number()) {
            cfg.tools.pen_width_px = clamp_value(t["pen_width_px"].get<double>(), 1.0, 30.0);
        }
        if (t.contains("highlighter_width_px") && t["highlighter_width_px"].is_number()) {
            cfg.tools.highlighter_width_px =
                clamp_value(t["highlighter_width_px"].get<double>(), 5.0, 60.0);
        }
        if (t.contains("highlighter_opacity") && t["highlighter_opacity"].is_number()) {
            cfg.tools.highlighter_opacity =
                clamp_value(t["highlighter_opacity"].get<double>(), 0.1, 0.8);
        }
        if (t.contains("pressure_sensitivity") && t["pressure_sensitivity"].is_boolean()) {
            cfg.tools.pressure_sensitivity = t["pressure_sensitivity"].get<bool>();
        }
    }

    if (j.contains("timer") && j["timer"].is_object()) {
        const auto& tm = j["timer"];
        if (tm.contains("default_mode") && tm["default_mode"].is_string()) {
            if (auto m = timer_mode_from_string(tm["default_mode"].get<std::string>())) {
                cfg.timer.default_mode = *m;
            }
        }
        if (tm.contains("default_countdown_sec") && tm["default_countdown_sec"].is_number_integer()) {
            const auto raw = tm["default_countdown_sec"].get<int64_t>();
            cfg.timer.default_countdown_sec = static_cast<uint32_t>(clamp_value<int64_t>(raw, 10, 86400));
        }
        if (tm.contains("warning_threshold_pct") && tm["warning_threshold_pct"].is_number_integer()) {
            const auto raw = tm["warning_threshold_pct"].get<int64_t>();
            cfg.timer.warning_threshold_pct = static_cast<uint32_t>(clamp_value<int64_t>(raw, 50, 99));
        }
        if (tm.contains("show_overtime") && tm["show_overtime"].is_boolean()) {
            cfg.timer.show_overtime = tm["show_overtime"].get<bool>();
        }
        if (tm.contains("visible_in_toolbar") && tm["visible_in_toolbar"].is_boolean()) {
            cfg.timer.visible_in_toolbar = tm["visible_in_toolbar"].get<bool>();
        }
    }

    if (j.contains("ui") && j["ui"].is_object()) {
        const auto& ui = j["ui"];
        if (ui.contains("toolbar_position") && ui["toolbar_position"].is_object()) {
            const auto& pos = ui["toolbar_position"];
            if (pos.contains("x") && pos["x"].is_number_integer()) {
                cfg.ui.toolbar_x = std::max(0, pos["x"].get<int>());
            }
            if (pos.contains("y") && pos["y"].is_number_integer()) {
                cfg.ui.toolbar_y = std::max(0, pos["y"].get<int>());
            }
        }
        if (ui.contains("auto_hide_toolbar") && ui["auto_hide_toolbar"].is_boolean()) {
            cfg.ui.auto_hide_toolbar = ui["auto_hide_toolbar"].get<bool>();
        }
        if (ui.contains("orientation") && ui["orientation"].is_string()) {
            cfg.ui.orientation = orientation_from_string(ui["orientation"].get<std::string>());
        }
        if (ui.contains("collapsed") && ui["collapsed"].is_boolean()) {
            cfg.ui.collapsed = ui["collapsed"].get<bool>();
        }
        read_string_if_valid(ui, "export_directory", cfg.ui.export_directory);
    }

    // Legacy default from older versions: resolve automatically to the OS Pictures folder.
    if (cfg.ui.export_directory == "~/Pictures/Annotations") {
        cfg.ui.export_directory.clear();
    }

    return cfg;
}

}  // namespace

ConfigManager::ConfigManager(std::filesystem::path config_path)
    : config_path_(std::move(config_path)) {}

std::filesystem::path ConfigManager::default_config_path() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        return std::filesystem::path(xdg) / "mint-ink-toolbar" / "config.json";
    }
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    // Al lanzarse desde el menú Inicio/Explorador, Windows no define HOME.
    // USERPROFILE evita resolver una ruta relativa dentro de Program Files.
    if (!home || !*home) {
        home = std::getenv("USERPROFILE");
    }
#endif
    const std::filesystem::path base = (home && *home) ? std::filesystem::path(home) : std::filesystem::path(".");
    return base / ".config" / "mint-ink-toolbar" / "config.json";
}

void ConfigManager::ensure_secure_directory(const std::filesystem::path& dir) {
    if (dir.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    #ifndef _WIN32
        ::chmod(dir.c_str(), S_IRWXU);
    #endif
}

ConfigLoadResult ConfigManager::load() {
    ConfigLoadResult result{};
    std::error_code ec;

    if (!std::filesystem::exists(config_path_, ec)) {
        (void)save(result.config);
        return result;
    }

    std::ifstream in(config_path_);
    if (!in.is_open()) {
        result.recovered_from_corruption = true;
        result.message = "No se pudo leer config.json; se cargó la configuración por defecto.";
        (void)save(result.config);
        return result;
    }

    try {
        nlohmann::json parsed;
        in >> parsed;
        if (!parsed.is_object()) {
            throw std::runtime_error("root is not JSON object");
        }
        result.config = parse_with_defaults(parsed);
        #ifndef _WIN32
            ::chmod(config_path_.c_str(), S_IRUSR | S_IWUSR);
        #endif
        return result;
    } catch (const std::exception& ex) {
        in.close();
        auto backup_path = config_path_;
        backup_path += ".bak";
        std::filesystem::rename(config_path_, backup_path, ec);
        if (!ec) {
            #ifndef _WIN32
                ::chmod(backup_path.c_str(), S_IRUSR | S_IWUSR);
            #endif
        }
        result.config = AppConfig{};
        result.recovered_from_corruption = true;
        result.message = std::string("config.json corrupto respaldado en config.json.bak: ") + ex.what();
        (void)save(result.config);
        return result;
    }
}

bool ConfigManager::save(const AppConfig& config, std::string* error_out) const {
    try {
        ensure_secure_directory(config_path_.parent_path());

        auto tmp_path = config_path_;
        tmp_path += ".tmp." + std::to_string(::getpid());

        {
            std::ofstream out(tmp_path, std::ios::trunc);
            if (!out.is_open()) {
                if (error_out) *error_out = "Unable to open temp config file";
                return false;
            }
            out << to_json(config).dump(2) << '\n';
            out.flush();
            if (!out.good()) {
                if (error_out) *error_out = "Failed writing config file";
                return false;
            }
        }
        #ifndef _WIN32
            if (::chmod(tmp_path.c_str(), S_IRUSR | S_IWUSR) != 0) {
                if (error_out) *error_out = "chmod 0600 failed";
                return false;
            }
        #endif

        std::error_code ec;
        std::filesystem::rename(tmp_path, config_path_, ec);
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
            if (error_out) *error_out = ec.message();
            return false;
        }
        return true;
    } catch (const std::exception& ex) {
        if (error_out) *error_out = ex.what();
        return false;
    }
}

}  // namespace mint_ink
