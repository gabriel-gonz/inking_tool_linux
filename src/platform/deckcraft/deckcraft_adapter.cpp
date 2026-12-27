#include "platform/deckcraft/deckcraft_adapter.hpp"

#ifndef _WIN32
#include <glib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace mint_ink {
namespace {
std::string to_lower_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

// Ejecuta deckcraft-cli contra la instancia abierta. `method` elige entre el
// canal de control (app.save, *.inspect) y los comandos del editor.
std::optional<nlohmann::json> run_app(
    const char* name, const nlohmann::json& params, bool method) {
    std::vector<std::string> args{"deckcraft-cli", "app", "--port", "7979"};
    if (method) args.emplace_back("--method");
    args.emplace_back(name);
    args.push_back(params.dump());
    std::vector<gchar*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);

    gchar* stdout_text = nullptr;
    gint wait_status = 0;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv.data(), nullptr,
        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL),
        nullptr, nullptr, &stdout_text, nullptr, &wait_status, nullptr);
    const bool ok = spawned && g_spawn_check_wait_status(wait_status, nullptr);
    const std::string text = stdout_text ? stdout_text : "";
    g_free(stdout_text);
    if (!ok) return std::nullopt;

    auto result = nlohmann::json::parse(text, nullptr, false);
    if (result.is_discarded()) return std::nullopt;
    return result;
}

std::optional<nlohmann::json> run_app_method(const char* method) {
    return run_app(method, nlohmann::json::object(), true);
}

std::optional<nlohmann::json> run_app_command(const char* command, const nlohmann::json& params) {
    return run_app(command, params, false);
}

bool is_same_document(const nlohmann::json& state, const std::string& expected_path) {
    if (!state.is_object()) return false;
    const auto path = state.find("path");
    if (path == state.end() || !path->is_string()) return false;
    std::error_code ec_a, ec_b;
    const auto expected = std::filesystem::weakly_canonical(expected_path, ec_a);
    const auto actual = std::filesystem::weakly_canonical(path->get<std::string>(), ec_b);
    return !ec_a && !ec_b && expected == actual;
}

std::string id_text(const nlohmann::json& id) {
    return id.is_string() ? id.get<std::string>() : id.dump();
}

// Índice proyectado según ui.inspect. Durante la proyección, document.inspect
// conserva la selección del editor y no sirve.
std::optional<int> projected_slide_index(const nlohmann::json& ui) {
    if (!ui.is_object()) return std::nullopt;
    const auto showing = ui.find("showing");
    if (showing == ui.end() || !showing->is_object()) return std::nullopt;
    const auto slide = showing->find("slide");
    if (slide == showing->end() || !slide->is_number_integer()) return std::nullopt;
    return slide->get<int>();
}

std::optional<std::vector<double>> number_list(
    const nlohmann::json& object, const char* key, std::size_t size) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->size() != size) return std::nullopt;
    std::vector<double> values;
    for (const auto& value : *it) {
        if (!value.is_number()) return std::nullopt;
        values.push_back(value.get<double>());
    }
    return values;
}

// Vuelve a la diapositiva que el usuario tenía seleccionada.
class SelectionRestorer {
public:
    explicit SelectionRestorer(nlohmann::json slide_id) : slide_id_(std::move(slide_id)) {}
    ~SelectionRestorer() { (void)run_app_command("slide.go", {{"id", slide_id_}}); }
    SelectionRestorer(const SelectionRestorer&) = delete;
    SelectionRestorer& operator=(const SelectionRestorer&) = delete;
private:
    nlohmann::json slide_id_;
};
}  // namespace

std::optional<std::string> DeckCraftAdapter::detect_active_pptx() {
    const auto ui = run_app_method("ui.inspect");
    const auto document = run_app_method("document.inspect");
    if (!ui || !document || !ui->is_object() || !document->is_object()) {
        return std::nullopt;
    }

    const auto docs_it = ui->find("documents");
    const auto path_it = document->find("path");
    if (docs_it == ui->end() || !docs_it->is_array() ||
        path_it == document->end() || !path_it->is_string()) {
        return std::nullopt;
    }

    const std::string active_path = path_it->get<std::string>();
    if (active_path.empty()) return std::nullopt;

    std::error_code ec;
    const std::filesystem::path active(active_path);
    if (!active.is_absolute() || !std::filesystem::is_regular_file(active, ec)) {
        return std::nullopt;
    }
    if (to_lower_ascii(active.extension().string()) != ".pptx") {
        return std::nullopt;
    }

    // ui.inspect lista los documentos abiertos; document.inspect identifica
    // cuál está activo. Deben referirse inequívocamente al mismo archivo.
    bool active_is_open = false;
    for (const auto& item : *docs_it) {
        if (!item.is_object()) continue;
        const auto item_path = item.find("path");
        if (item_path == item.end() || !item_path->is_string()) continue;
        const std::filesystem::path listed(item_path->get<std::string>());
        std::error_code listed_ec;
        const auto listed_abs = std::filesystem::weakly_canonical(listed, listed_ec);
        const auto active_abs = std::filesystem::weakly_canonical(active, ec);
        if (!listed_ec && !ec && listed_abs == active_abs) {
            active_is_open = true;
            break;
        }
    }
    if (!active_is_open) return std::nullopt;

    const auto canonical = std::filesystem::weakly_canonical(active, ec);
    return ec ? std::optional<std::string>(active.string())
              : std::optional<std::string>(canonical.string());
}

std::optional<bool> DeckCraftAdapter::is_document_open(const std::string& path) {
    const auto ui = run_app_method("ui.inspect");
    if (!ui || !ui->is_object()) return std::nullopt;
    const auto docs = ui->find("documents");
    if (docs == ui->end() || !docs->is_array()) return std::nullopt;

    std::error_code ec;
    const auto expected = std::filesystem::weakly_canonical(path, ec);
    for (const auto& item : *docs) {
        if (!item.is_object()) continue;
        const auto item_path = item.find("path");
        if (item_path == item.end() || !item_path->is_string()) continue;
        std::error_code item_ec;
        const auto listed = std::filesystem::weakly_canonical(
            item_path->get<std::string>(), item_ec);
        if (!ec && !item_ec && listed == expected) return true;
    }
    return false;
}

bool DeckCraftAdapter::insert_ink_and_save(
    const std::string& expected_path, const std::vector<InkLayer>& layers,
    std::string* error_out) {
    auto fail = [&](const char* message) {
        if (error_out) *error_out = message;
        return false;
    };

    // No modificar un documento distinto al que Mint Ink tiene vinculado.
    const auto before = run_app_method("document.inspect");
    if (!before || !is_same_document(*before, expected_path)) {
        return fail("DeckCraft no confirmó que el PPTX activo sea el mismo archivo "
                    "que Mint Ink tiene abierto.");
    }
    const auto slide_size = number_list(*before, "slideSize", 2);
    const auto slides = before->find("slides");
    const auto selection = before->find("selection");
    if (!slide_size || slides == before->end() || !slides->is_array() ||
        selection == before->end() || !selection->is_object()) {
        return fail("DeckCraft no informó las diapositivas de la presentación.");
    }

    // Resolver todos los IDs antes de tocar el documento.
    std::map<std::string, nlohmann::json> ids;
    nlohmann::json selected_id;
    const auto selected_index = selection->find("slide");
    for (std::size_t i = 0; i < slides->size(); ++i) {
        const auto id = (*slides)[i].find("id");
        if (id == (*slides)[i].end()) continue;
        ids[id_text(*id)] = *id;
        if (selected_index != selection->end() && *selected_index == i) selected_id = *id;
    }
    for (const auto& layer : layers) {
        if (ids.count(layer.slide_id) == 0) {
            return fail("Una diapositiva con trazos ya no existe en DeckCraft.");
        }
    }

    std::vector<std::pair<nlohmann::json, nlohmann::json>> inserted;  // diapositiva, objeto
    auto roll_back = [&]() {
        for (const auto& [slide, shape] : inserted) {
            if (run_app_command("slide.go", {{"id", slide}})) {
                (void)run_app_command("edit.delete", {{"ids", nlohmann::json::array({shape})}});
            }
        }
    };

    {
        std::optional<SelectionRestorer> restore;
        if (!layers.empty() && !selected_id.is_null()) restore.emplace(selected_id);
        for (const auto& layer : layers) {
            const auto& slide = ids.at(layer.slide_id);
            const double w = (*slide_size)[0], h = (*slide_size)[1];
            std::optional<nlohmann::json> picture;
            if (run_app_command("slide.go", {{"id", slide}})) {
                picture = run_app_command("insert.picture", {
                    {"path", layer.png.string()}, {"name", layer.name},
                    {"rect", {layer.x * w, layer.y * h, layer.width * w, layer.height * h}}});
            }
            if (!picture || !picture->is_object() || !picture->contains("id")) {
                roll_back();
                return fail("DeckCraft no pudo insertar los trazos en la presentación.");
            }
            const auto shape = picture->at("id");
            inserted.emplace_back(slide, shape);
            // El ID solo se resuelve en la diapositiva actual: si el usuario
            // cambió de diapositiva entre ambos pasos, esto falla.
            if (!run_app_command("shape.rename", {{"id", shape}, {"name", layer.name}})) {
                roll_back();
                return fail("DeckCraft cambió de diapositiva mientras se insertaban los trazos.");
            }
        }
    }

    // app.save persiste el documento activo; dirty=false es su confirmación.
    bool saved = false;
    if (run_app_method("app.save")) {
        for (int attempt = 0; attempt < 50 && !saved; ++attempt) {
            const auto state = run_app_method("document.inspect");
            saved = state && is_same_document(*state, expected_path) &&
                    state->value("dirty", true) == false;
            if (!saved) g_usleep(100000);
        }
    }
    if (!saved || (!layers.empty() && !pptx_contains_layers(expected_path, layers))) {
        std::optional<SelectionRestorer> restore;
        if (!inserted.empty() && !selected_id.is_null()) restore.emplace(selected_id);
        roll_back();
        return fail("DeckCraft no confirmó el guardado de la presentación. "
                    "Los trazos siguen en la pizarra.");
    }
    return true;
}

bool DeckCraftAdapter::is_presenting() {
    const auto ui = run_app_method("ui.inspect");
    return ui && projected_slide_index(*ui).has_value();
}

bool DeckCraftAdapter::query_selection(
    const std::string& expected_path, DeckCraftSlideSelection& selection) {
    const auto state = run_app_method("document.inspect");
    if (!state || !is_same_document(*state, expected_path)) return false;

    const auto selection_it = state->find("selection");
    const auto slides_it = state->find("slides");
    if (selection_it == state->end() || !selection_it->is_object() ||
        slides_it == state->end() || !slides_it->is_array() ||
        slides_it->empty()) return false;

    const auto slide_it = selection_it->find("slide");
    if (slide_it == selection_it->end() || !slide_it->is_number_integer()) return false;
    const auto ui = run_app_method("ui.inspect");
    const auto projected = ui ? projected_slide_index(*ui) : std::nullopt;
    const int zero_based = projected.value_or(slide_it->get<int>());
    const int count = static_cast<int>(slides_it->size());
    if (zero_based < 0 || zero_based >= count) return false;

    std::vector<std::string> resolved_ids;
    resolved_ids.reserve(slides_it->size());
    for (const auto& slide : *slides_it) {
        if (!slide.is_object()) return false;
        const auto id_it = slide.find("id");
        if (id_it == slide.end() ||
            !(id_it->is_string() || id_it->is_number_integer())) return false;
        resolved_ids.push_back(id_text(*id_it));
    }
    if (std::set<std::string>(resolved_ids.begin(), resolved_ids.end()).size() !=
        resolved_ids.size()) return false;

    selection.page_number = zero_based + 1;
    selection.total_pages = count;
    selection.slide_ids = std::move(resolved_ids);
    selection.presenting = projected.has_value();
    selection.slide_aspect = 0.0;
    selection.slide_in_window.reset();
    if (const auto size = number_list(*state, "slideSize", 2); size && (*size)[1] > 0.0) {
        selection.slide_aspect = (*size)[0] / (*size)[1];
    }
    if (ui && ui->is_object()) {
        const auto rect = number_list(*ui, "slideRect", 4);
        const auto window = number_list(*ui, "window", 2);
        if (rect && window && (*window)[0] > 0.0 && (*window)[1] > 0.0) {
            selection.slide_in_window = SlideRect{
                (*rect)[0] / (*window)[0], (*rect)[1] / (*window)[1],
                (*rect)[2] / (*window)[0], (*rect)[3] / (*window)[1]};
        }
    }
    return true;
}

}  // namespace mint_ink
#endif
