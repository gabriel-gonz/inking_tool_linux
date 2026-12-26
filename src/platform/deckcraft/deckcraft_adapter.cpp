#include "platform/deckcraft/deckcraft_adapter.hpp"

#ifndef _WIN32
#include <glib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace mint_ink {
namespace {
std::string to_lower_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

std::optional<nlohmann::json> run_app_method(const char* method) {
    gchar* argv[] = {
        const_cast<gchar*>("deckcraft-cli"),
        const_cast<gchar*>("app"),
        const_cast<gchar*>("--port"),
        const_cast<gchar*>("7979"),
        const_cast<gchar*>("--method"),
        const_cast<gchar*>(method),
        const_cast<gchar*>("{}"),
        nullptr
    };
    gchar* stdout_text = nullptr;
    gchar* stderr_text = nullptr;
    gint wait_status = 0;
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
        &stdout_text, &stderr_text, &wait_status, &error);
    if (!spawned) {
        if (error) g_error_free(error);
        g_free(stdout_text);
        g_free(stderr_text);
        return std::nullopt;
    }

    GError* status_error = nullptr;
    const gboolean exited_ok = g_spawn_check_wait_status(wait_status, &status_error);
    if (!exited_ok) {
        if (status_error) g_error_free(status_error);
        g_free(stdout_text);
        g_free(stderr_text);
        return std::nullopt;
    }
    g_free(stderr_text);

    std::optional<nlohmann::json> result;
    try {
        if (stdout_text && *stdout_text) {
            result = nlohmann::json::parse(stdout_text);
        }
    } catch (const nlohmann::json::exception&) {
        result = std::nullopt;
    }
    g_free(stdout_text);
    return result;
}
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

bool DeckCraftAdapter::save_active_pptx(
    const std::string& expected_path, std::string* error_out) {
    auto run_app_method = [](const char* method) -> std::optional<nlohmann::json> {
        gchar* argv[] = {
            const_cast<gchar*>("deckcraft-cli"),
            const_cast<gchar*>("app"),
            const_cast<gchar*>("--port"),
            const_cast<gchar*>("7979"),
            const_cast<gchar*>("--method"),
            const_cast<gchar*>(method),
            const_cast<gchar*>("{}"),
            nullptr
        };
        gchar* stdout_text = nullptr;
        gchar* stderr_text = nullptr;
        gint wait_status = 0;
        GError* error = nullptr;
        const gboolean spawned = g_spawn_sync(
            nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
            &stdout_text, &stderr_text, &wait_status, &error);
        if (!spawned) {
            if (error) g_error_free(error);
            g_free(stdout_text);
            g_free(stderr_text);
            return std::nullopt;
        }

        GError* status_error = nullptr;
        const gboolean exited_ok = g_spawn_check_wait_status(wait_status, &status_error);
        if (!exited_ok) {
            if (status_error) g_error_free(status_error);
            g_free(stdout_text);
            g_free(stderr_text);
            return std::nullopt;
        }

        std::optional<nlohmann::json> result;
        try {
            if (stdout_text && *stdout_text) {
                result = nlohmann::json::parse(stdout_text);
            }
        } catch (const nlohmann::json::exception&) {
            result = std::nullopt;
        }
        g_free(stdout_text);
        g_free(stderr_text);
        return result;
    };

    auto same_active_document = [&](const nlohmann::json& state) {
        if (!state.is_object()) return false;
        const auto path_it = state.find("path");
        if (path_it == state.end() || !path_it->is_string()) return false;
        std::error_code ec_a, ec_b;
        const auto expected = std::filesystem::weakly_canonical(expected_path, ec_a);
        const auto actual = std::filesystem::weakly_canonical(path_it->get<std::string>(), ec_b);
        return !ec_a && !ec_b && expected == actual;
    };

    // No guardar un documento distinto al que Mint Ink tiene vinculado.
    const auto before = run_app_method("document.inspect");
    if (!before || !same_active_document(*before)) {
        if (error_out) *error_out =
            "DeckCraft no confirmó que el PPTX activo sea el mismo archivo que Mint Ink tiene abierto.";
        return false;
    }

    // Guardar una copia previa para poder recuperar overlays Mint Ink que
    // DeckCraft no conserva al serializar el PPTX.
    const auto backup_dir = std::filesystem::temp_directory_path() /
        ("mint_ink_deckcraft_backup_" +
         std::to_string(g_get_monotonic_time()));
    std::error_code backup_ec;
    std::filesystem::create_directories(backup_dir, backup_ec);
    const auto backup_pptx = backup_dir / "before_deckcraft_save.pptx";
    if (backup_ec || !std::filesystem::copy_file(
            expected_path, backup_pptx,
            std::filesystem::copy_options::overwrite_existing, backup_ec) || backup_ec) {
        if (error_out) *error_out =
            "No se pudo crear una copia de seguridad de los trazos antes del guardado de DeckCraft.";
        std::filesystem::remove_all(backup_dir, backup_ec);
        return false;
    }

    // app.save persiste el documento que está activo en DeckCraft.
    if (!run_app_method("app.save")) {
        if (error_out) *error_out =
            "DeckCraft no pudo ejecutar el guardado nativo de la presentación.";
        std::filesystem::remove_all(backup_dir, backup_ec);
        return false;
    }

    // Esperar confirmación real del modelo; no basta con que el CLI termine.
    for (int attempt = 0; attempt < 50; ++attempt) {
        const auto state = run_app_method("document.inspect");
        if (state && same_active_document(*state)) {
            const auto dirty_it = state->find("dirty");
            if (dirty_it != state->end() && dirty_it->is_boolean() &&
                !dirty_it->get<bool>()) {
                std::error_code ec;
                if (std::filesystem::is_regular_file(expected_path, ec) && !ec) {
                    // Restaurar únicamente objetos gráficos MintInk_ de la copia
                    // previa. Se conserva el contenido actual de DeckCraft y se
                    // fusionan los overlays por posición de diapositiva.
                    static const char* restore_script = R"PY(
import os, posixpath, sys, tempfile, zipfile
import xml.etree.ElementTree as ET
backup, target = sys.argv[1], sys.argv[2]
P = "http://schemas.openxmlformats.org/presentationml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
REL = "http://schemas.openxmlformats.org/package/2006/relationships"
IMG = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/image"
CT = "http://schemas.openxmlformats.org/package/2006/content-types"
ET.register_namespace("p", P); ET.register_namespace("a", A)
ET.register_namespace("r", R); ET.register_namespace("", REL)
def slides(z):
    pres = ET.fromstring(z.read("ppt/presentation.xml"))
    relroot = ET.fromstring(z.read("ppt/_rels/presentation.xml.rels"))
    rels = {x.attrib.get("Id"):x.attrib.get("Target") for x in relroot}
    out={}
    for sid in pres.findall(f".//{{{P}}}sldId"):
        # p:sldId/@id is the presentation-level identity of an existing
        # slide. It survives slide reordering and avoids pairing overlays
        # with a different slide merely because its numeric position changed.
        slide_id=sid.attrib.get("id")
        rid=sid.attrib.get(f"{{{R}}}id")
        t=rels.get(rid)
        if not slide_id or not t: continue
        p=posixpath.normpath(t.lstrip("/") if t.startswith("/") else
            (t if t.startswith("ppt/") else posixpath.join("ppt",t)))
        if p in z.namelist(): out[slide_id]=p
    return out
with zipfile.ZipFile(backup) as bz, zipfile.ZipFile(target) as tz:
    bnames=set(bz.namelist()); tnames=set(tz.namelist())
    bs=slides(bz); ts=slides(tz)
    updates={}; media={}
    for index,(slide_id,bp) in enumerate(bs.items(),1):
        tp=ts.get(slide_id)
        if tp is None: continue
        broot=ET.fromstring(bz.read(bp))
        b_rel_name=posixpath.join(posixpath.dirname(bp),"_rels",posixpath.basename(bp)+".rels")
        if b_rel_name not in bnames: continue
        brr=ET.fromstring(bz.read(b_rel_name))
        b_rel={x.attrib.get("Id"):x for x in brr}
        t_rel_name=posixpath.join(posixpath.dirname(tp),"_rels",posixpath.basename(tp)+".rels")
        trr=ET.fromstring(tz.read(t_rel_name)) if t_rel_name in tnames else ET.Element(f"{{{REL}}}Relationships")
        used={x.attrib.get("Id") for x in trr}
        troot=ET.fromstring(tz.read(tp))
        tsp=troot.find(f".//{{{P}}}spTree")
        if tsp is None: continue
        changed=False
        # The post-save file may still contain overlays. Replace them with
        # the backup copies rather than appending duplicates on every save.
        for existing in list(tsp.findall(f"{{{P}}}pic")):
            nv=existing.find(f".//{{{P}}}cNvPr")
            if nv is not None and nv.attrib.get("name","").startswith("MintInk_"):
                tsp.remove(existing)
                changed=True
        for pic in broot.findall(f".//{{{P}}}pic"):
            nv=pic.find(f".//{{{P}}}cNvPr")
            if nv is None or not nv.attrib.get("name","").startswith("MintInk_"): continue
            blip=pic.find(f".//{{{A}}}blip")
            if blip is None: continue
            oldrid=blip.attrib.get(f"{{{R}}}embed")
            oldrel=b_rel.get(oldrid)
            if oldrel is None or oldrel.attrib.get("Type") != IMG: continue
            oldtarget=oldrel.attrib.get("Target","")
            source=posixpath.normpath(posixpath.join(posixpath.dirname(bp),oldtarget))
            if source not in bnames: continue
            ext=os.path.splitext(source)[1] or ".bin"
            media_name=f"mint_ink_preserved_slide_{index}_{len(media)+1}{ext}"
            new_media=f"ppt/media/{media_name}"
            media[new_media]=bz.read(source)
            rid=f"rIdMintInkPreserved{index}_{len(used)+1}"
            while rid in used: rid += "x"
            used.add(rid)
            ET.SubElement(trr,f"{{{REL}}}Relationship",
                Id=rid,Type=IMG,Target=f"../media/{media_name}")
            clone=ET.fromstring(ET.tostring(pic))
            clone_blip=clone.find(f".//{{{A}}}blip")
            clone_blip.set(f"{{{R}}}embed",rid)
            clone_nv=clone.find(f".//{{{P}}}cNvPr")
            ids=[]
            for node in tsp.iter(f"{{{P}}}cNvPr"):
                try: ids.append(int(node.attrib.get("id","0")))
                except ValueError: pass
            clone_nv.set("id",str(max(ids+[1])+1))
            extlst=tsp.find(f"{{{P}}}extLst")
            pos=list(tsp).index(extlst) if extlst is not None else len(tsp)
            tsp.insert(pos,clone); changed=True
        if changed:
            updates[tp]=ET.tostring(troot,encoding="utf-8",xml_declaration=True)
            updates[t_rel_name]=ET.tostring(trr,encoding="utf-8",xml_declaration=True)
    if media:
        ctroot=ET.fromstring(tz.read("[Content_Types].xml"))
        if not any(x.attrib.get("Extension","").lower()=="png" for x in ctroot):
            ET.SubElement(ctroot,f"{{{CT}}}Default",Extension="png",ContentType="image/png")
        updates["[Content_Types].xml"]=ET.tostring(ctroot,encoding="utf-8",xml_declaration=True)
    fd,tmp=tempfile.mkstemp(suffix=".pptx",dir=os.path.dirname(os.path.abspath(target)))
    os.close(fd)
    with zipfile.ZipFile(tmp,"w",zipfile.ZIP_DEFLATED) as out:
        for item in tz.infolist():
            if item.filename not in updates and item.filename not in media:
                out.writestr(item,tz.read(item.filename))
        for name,data in updates.items(): out.writestr(name,data)
        for name,data in media.items(): out.writestr(name,data)
os.replace(tmp,target)
)PY";
                    const auto restore_py = backup_dir / "restore_mint_ink.py";
                    {
                        std::ofstream script_file(restore_py, std::ios::binary);
                        script_file << restore_script;
                    }
                    gchar* restore_argv[] = {
                        const_cast<gchar*>("python3"),
                        const_cast<gchar*>(restore_py.c_str()),
                        const_cast<gchar*>(backup_pptx.c_str()),
                        const_cast<gchar*>(expected_path.c_str()),
                        nullptr
                    };
                    gchar* restore_out = nullptr;
                    gchar* restore_err = nullptr;
                    gint restore_status = 0;
                    GError* restore_error = nullptr;
                    const gboolean restore_spawned = g_spawn_sync(
                        nullptr, restore_argv, nullptr, G_SPAWN_SEARCH_PATH,
                        nullptr, nullptr, &restore_out, &restore_err,
                        &restore_status, &restore_error);
                    const gboolean restore_ok = restore_spawned &&
                        g_spawn_check_wait_status(restore_status, nullptr);
                    g_free(restore_out);
                    if (restore_err && *restore_err) {
                        if (error_out) *error_out =
                            std::string("DeckCraft guardó, pero no se pudieron restaurar los trazos antiguos: ") +
                            restore_err;
                    }
                    g_free(restore_err);
                    if (restore_error) g_error_free(restore_error);
                    std::filesystem::remove_all(backup_dir, backup_ec);
                    if (!restore_ok) {
                        if (error_out && error_out->empty()) *error_out =
                            "DeckCraft guardó el archivo, pero falló la restauración de las anotaciones antiguas.";
                        return false;
                    }
                    return true;
                }
            }
        }
        g_usleep(100000);
    }

    std::filesystem::remove_all(backup_dir, backup_ec);
    if (error_out) *error_out =
        "DeckCraft recibió la solicitud de guardado, pero no confirmó dirty=false "
        "para el mismo PPTX. No se modificó el archivo con los trazos.";
    return false;
}

namespace {
// Diapositiva que DeckCraft está proyectando, según ui.inspect. Durante la
// proyección, document.inspect conserva la selección del editor y no sirve.
std::optional<int> projected_slide_index() {
    gchar* argv[] = {
        const_cast<gchar*>("deckcraft-cli"),
        const_cast<gchar*>("app"),
        const_cast<gchar*>("--port"),
        const_cast<gchar*>("7979"),
        const_cast<gchar*>("--method"),
        const_cast<gchar*>("ui.inspect"),
        const_cast<gchar*>("{}"),
        nullptr
    };
    gchar* stdout_text = nullptr;
    gint wait_status = 0;
    if (!g_spawn_sync(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
                      &stdout_text, nullptr, &wait_status, nullptr)) {
        return std::nullopt;
    }
    const bool exited_ok = g_spawn_check_wait_status(wait_status, nullptr);
    const std::string text = stdout_text ? stdout_text : "";
    g_free(stdout_text);
    if (!exited_ok) return std::nullopt;

    const auto state = nlohmann::json::parse(text, nullptr, false);
    if (!state.is_object()) return std::nullopt;
    const auto showing = state.find("showing");
    if (showing == state.end() || !showing->is_object()) return std::nullopt;
    const auto slide = showing->find("slide");
    if (slide == showing->end() || !slide->is_number_integer()) return std::nullopt;
    return slide->get<int>();
}
}  // namespace

bool DeckCraftAdapter::is_presenting() {
    return projected_slide_index().has_value();
}

bool DeckCraftAdapter::query_selection(
    const std::string& expected_path, DeckCraftSlideSelection& selection) {
    gchar* argv[] = {
        const_cast<gchar*>("deckcraft-cli"),
        const_cast<gchar*>("app"),
        const_cast<gchar*>("--port"),
        const_cast<gchar*>("7979"),
        const_cast<gchar*>("--method"),
        const_cast<gchar*>("document.inspect"),
        const_cast<gchar*>("{}"),
        nullptr
    };
    gchar* stdout_text = nullptr;
    gchar* stderr_text = nullptr;
    gint wait_status = 0;
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
        &stdout_text, &stderr_text, &wait_status, &error);
    if (!spawned) {
        if (error) g_error_free(error);
        g_free(stdout_text);
        g_free(stderr_text);
        return false;
    }
    GError* status_error = nullptr;
    const gboolean exited_ok = g_spawn_check_wait_status(wait_status, &status_error);
    if (!exited_ok) {
        if (status_error) g_error_free(status_error);
        g_free(stdout_text);
        g_free(stderr_text);
        return false;
    }

    std::optional<nlohmann::json> state;
    try {
        if (stdout_text && *stdout_text) state = nlohmann::json::parse(stdout_text);
    } catch (const nlohmann::json::exception&) {
        state = std::nullopt;
    }
    g_free(stdout_text);
    g_free(stderr_text);
    if (!state || !state->is_object()) return false;

    const auto path_it = state->find("path");
    const auto selection_it = state->find("selection");
    const auto slides_it = state->find("slides");
    if (path_it == state->end() || !path_it->is_string() ||
        selection_it == state->end() || !selection_it->is_object() ||
        slides_it == state->end() || !slides_it->is_array() ||
        slides_it->empty()) return false;

    std::error_code ec_a, ec_b;
    const auto expected = std::filesystem::weakly_canonical(expected_path, ec_a);
    const auto actual = std::filesystem::weakly_canonical(path_it->get<std::string>(), ec_b);
    if (ec_a || ec_b || expected != actual) return false;

    const auto slide_it = selection_it->find("slide");
    if (slide_it == selection_it->end() || !slide_it->is_number_integer()) return false;
    const int zero_based = projected_slide_index().value_or(slide_it->get<int>());
    const int count = static_cast<int>(slides_it->size());
    if (zero_based < 0 || zero_based >= count) return false;

    std::vector<std::string> resolved_ids;
    resolved_ids.reserve(slides_it->size());
    for (const auto& slide : *slides_it) {
        if (!slide.is_object()) return false;
        const auto id_it = slide.find("id");
        if (id_it == slide.end() ||
            !(id_it->is_string() || id_it->is_number_integer())) return false;
        resolved_ids.push_back(id_it->is_string()
            ? id_it->get<std::string>() : id_it->dump());
    }
    if (std::set<std::string>(resolved_ids.begin(), resolved_ids.end()).size() !=
        resolved_ids.size()) return false;

    selection.page_number = zero_based + 1;
    selection.total_pages = count;
    selection.slide_ids = std::move(resolved_ids);
    return true;
}

}  // namespace mint_ink
#endif
