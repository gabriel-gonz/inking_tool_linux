#include "export/presentation_exporter.hpp"
#include "graphics/cairo_renderer.hpp"

#include <cairo/cairo-pdf.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace mint_ink {

namespace {

std::string shell_quote(const std::string& s) {
#ifdef _WIN32
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else out += c;
    }
    out += "\"";
    return out;
#else
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
#endif
}

std::filesystem::path make_export_temp_dir() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("mint_ink_export_" + std::to_string(now));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

const char* kPptxInjectPythonScript = R"PY(
import json, os, posixpath, sys, zipfile, hashlib
import xml.etree.ElementTree as ET

with open(sys.argv[1], "r", encoding="utf-8") as f:
    manifest = json.load(f)

src_pptx = manifest["input"]
dst_pptx = manifest["output"]
# Resolve annotations through persistent UNO slide identities, not stale page numbers.
slide_ids = manifest.get("slide_ids", [])
id_to_page = {slide_id: index for index, slide_id in enumerate(slide_ids, start=1) if slide_id}
pages = {}
for old_page, info in manifest["pages"].items():
    if isinstance(info, str):
        raise RuntimeError("Manifiesto sin identidad de diapositiva; vuelve a sincronizar antes de guardar.")
    slide_id = info.get("slide_id", "")
    if not slide_id or slide_id not in id_to_page:
        raise RuntimeError("No se puede resolver la identidad de la diapositiva anotada (página registrada %s, ID %r). Se cancela el guardado para evitar colocar trazos en otra diapositiva." % (old_page, slide_id))
    current_page = id_to_page[slide_id]
    if current_page in pages:
        raise RuntimeError("Dos entradas de anotación apuntan a la misma diapositiva %d." % current_page)
    pages[current_page] = {k: v for k, v in info.items() if k != "slide_id"}

NS_P = "http://schemas.openxmlformats.org/presentationml/2006/main"
NS_A = "http://schemas.openxmlformats.org/drawingml/2006/main"
NS_R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
NS_REL = "http://schemas.openxmlformats.org/package/2006/relationships"
NS_CT = "http://schemas.openxmlformats.org/package/2006/content-types"
REL_IMAGE = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/image"

ET.register_namespace("p", NS_P)
ET.register_namespace("a", NS_A)
ET.register_namespace("r", NS_R)
ET.register_namespace("", NS_REL)


def is_mint_ink_pic(pic):
    # Sólo reemplazar la capa generada por la sesión actual. Los overlays
    # heredados MintInk_<n> deben permanecer intactos.
    for cNvPr in pic.iter(f"{{{NS_P}}}cNvPr"):
        name = cNvPr.attrib.get("name", "")
        if name.startswith("MintInk_Current_"):
            return True
    return False


if os.path.abspath(src_pptx) == os.path.abspath(dst_pptx):
    raise RuntimeError("El archivo temporal de salida no puede ser el mismo que el PPTX de entrada.")

with zipfile.ZipFile(src_pptx, "r") as zin:
    names = set(zin.namelist())
    required_parts = {
        "[Content_Types].xml",
        "ppt/presentation.xml",
        "ppt/_rels/presentation.xml.rels",
    }
    missing_parts = sorted(required_parts - names)
    if missing_parts:
        raise RuntimeError(
            "El archivo de entrada no es un paquete PPTX OOXML válido. "
            "Faltan: " + ", ".join(missing_parts) +
            ". Si el documento es ODP con extensión .pptx, guárdalo/exportalo "
            "realmente como PowerPoint antes de usar el exporter."
        )
    try:
        pres_xml = ET.fromstring(zin.read("ppt/presentation.xml"))
        pres_rels_root = ET.fromstring(zin.read("ppt/_rels/presentation.xml.rels"))
        content_types_root = ET.fromstring(zin.read("[Content_Types].xml"))
    except ET.ParseError as exc:
        raise RuntimeError("El PPTX de entrada contiene XML inválido: " + str(exc))

    if pres_xml.tag.rsplit("}", 1)[-1] != "presentation":
        raise RuntimeError("ppt/presentation.xml no contiene el elemento presentation.")
    if content_types_root.tag.rsplit("}", 1)[-1] != "Types":
        raise RuntimeError("[Content_Types].xml no contiene el elemento Types.")
    pres_rels_name = "ppt/_rels/presentation.xml.rels"
    pres_rels_root = ET.fromstring(zin.read(pres_rels_name))
    # Read relationship attributes by local name as some producers serialize
    # namespace prefixes differently while preserving the OOXML namespace URI.
    rel_targets = {}
    for rel in list(pres_rels_root):
        # Relationship attributes are unqualified in package relationships XML.
        rel_id = rel.attrib.get("Id")
        target = rel.attrib.get("Target")
        target_mode = rel.attrib.get("TargetMode")
        if not rel_id or not target or target_mode == "External":
            continue
        rel_targets[rel_id] = target

    slide_paths = {}
    slide_list = pres_xml.find(f".//{{{NS_P}}}sldIdLst")
    if slide_list is None:
        # Namespace-prefix-independent fallback.
        slide_list = next((node for node in pres_xml.iter()
                           if node.tag.rsplit("}", 1)[-1] == "sldIdLst"), None)
    if slide_list is not None:
        for page_num, slide_id in enumerate(list(slide_list), start=1):
            # p:sldId has its own unqualified numeric "id" AND an
            # r:id relationship reference. Never collapse both to local-name "id".
            rid = slide_id.attrib.get(f"{{{NS_R}}}id")
            target = rel_targets.get(rid)
            if not target:
                continue
            if target.startswith("/"):
                slide_path = posixpath.normpath(target.lstrip("/"))
            elif target.startswith("ppt/"):
                slide_path = posixpath.normpath(target)
            else:
                slide_path = posixpath.normpath(posixpath.join("ppt", target))
            slide_paths[page_num] = slide_path
    sld_sz = pres_xml.find(f".//{{{NS_P}}}sldSz")
    cx = sld_sz.attrib.get("cx", "12192000") if sld_sz is not None else "12192000"
    cy = sld_sz.attrib.get("cy", "6858000") if sld_sz is not None else "6858000"

    skip_names = set()
    injected = {}

    # Una entrada vacía no significa que el usuario haya borrado la anotación:
    # los trazos históricos del PPTX no se cargan al lienzo de Mint Ink.
    # Sólo reemplazamos overlays cuando existe un PNG nuevo que los sustituya.
    touched = set()
    for page_num, page_info in pages.items():
        if isinstance(page_info, str):
            page_was_touched = bool(page_info)
        else:
            # Una página vaciada también está modificada: debemos retirar
            # su overlay Mint Ink anterior, aunque no haya un PNG nuevo.
            page_was_touched = bool(page_info.get("empty")) or bool(page_info.get("png"))
        if page_was_touched:
            touched.add(int(page_num))

    # Remove previous MintInk media only for pages with a new rendered overlay.
    # Empty pages are preserved: an empty Mint Ink canvas is not proof that
    # the original PPTX had no historical annotation.
    for name in zin.namelist():
        base = os.path.basename(name)
        if base.startswith("mint_ink_session_slide_") and base.lower().endswith(".png"):
            try:
                n = int(base[len("mint_ink_session_slide_"):-len(".png")])
            except Exception:
                continue
            if n in touched:
                skip_names.add(name)

    # Clean only touched slides/rels of previous MintInk overlays.
    for page_num in touched:
        slide_xml_name = slide_paths.get(page_num)
        if not slide_xml_name:
            continue
        rels_name = posixpath.join(posixpath.dirname(slide_xml_name), "_rels",
                                   posixpath.basename(slide_xml_name) + ".rels")
        if rels_name in names:
            rels_root = ET.fromstring(zin.read(rels_name))
            removed_ids = set()
            changed = False
            for rel in list(rels_root):
                target = rel.attrib.get("Target", "")
                rid = rel.attrib.get("Id", "")
                if "mint_ink_session_slide_" in target:
                    removed_ids.add(rid)
                    rels_root.remove(rel)
                    changed = True
            if changed:
                injected[rels_name] = ET.tostring(rels_root, encoding="utf-8", xml_declaration=True)
                skip_names.add(rels_name)

        if slide_xml_name in names:
            slide_root = ET.fromstring(zin.read(slide_xml_name))
            sp_tree = slide_root.find(f".//{{{NS_P}}}spTree")
            if sp_tree is not None:
                changed = False
                for pic in list(sp_tree.findall(f"{{{NS_P}}}pic")):
                    if is_mint_ink_pic(pic):
                        sp_tree.remove(pic)
                        changed = True
                if changed:
                    injected[slide_xml_name] = ET.tostring(slide_root, encoding="utf-8", xml_declaration=True)
                    skip_names.add(slide_xml_name)

    # Drop helper keys from injected map.
    for k in [k for k in injected.keys() if k.startswith("__removed_ids__")]:
        del injected[k]

    for page_num, page_info in pages.items():
        # Compat: formato antiguo {"page":"path.png"}
        if isinstance(page_info, str):
            page_info = {"png": page_info, "x": 0, "y": 0, "w": 0, "h": 0, "ref_w": 0, "ref_h": 0}
        if page_info.get("empty") or not page_info.get("png"):
            # No borrar anotaciones históricas cuando esta sesión no tiene
            # una versión nueva del trazo para sustituirlas.
            continue
        png_path = page_info["png"]
        off_x = int(page_info.get("x", 0))
        off_y = int(page_info.get("y", 0))
        img_w = int(page_info.get("w", 0))
        img_h = int(page_info.get("h", 0))
        ref_w = int(page_info.get("ref_w", 0)) or 1
        ref_h = int(page_info.get("ref_h", 0)) or 1

        # Mapear recorte (px en coordenadas de referencia) a EMUs de la diapositiva.
        slide_cx = int(float(cx))
        slide_cy = int(float(cy))
        if img_w > 0 and img_h > 0:
            x_emu = int(round(off_x * slide_cx / ref_w))
            y_emu = int(round(off_y * slide_cy / ref_h))
            cx_emu = max(1, int(round(img_w * slide_cx / ref_w)))
            cy_emu = max(1, int(round(img_h * slide_cy / ref_h)))
        else:
            x_emu, y_emu, cx_emu, cy_emu = 0, 0, slide_cx, slide_cy

        slide_xml_name = slide_paths.get(page_num)
        if not slide_xml_name or slide_xml_name not in names:
            available = ", ".join(
                f"{idx}:{path}" for idx, path in sorted(slide_paths.items())
            ) or "(ninguna relación de diapositiva pudo resolverse)"
            raise RuntimeError(
                f"No se encontró la diapositiva {page_num} en la secuencia real del PPTX. "
                f"Ruta resuelta: {slide_xml_name!r}. Diapositivas reconocidas: {available}. "
                "Comprueba que ppt/presentation.xml y ppt/_rels/presentation.xml.rels "
                "contengan relaciones válidas."
            )
        rels_name = posixpath.join(posixpath.dirname(slide_xml_name), "_rels",
                                   posixpath.basename(slide_xml_name) + ".rels")
        media_name = f"ppt/media/mint_ink_session_slide_{page_num}.png"
        if slide_xml_name not in names:
            continue

        # Update .rels
        if rels_name in injected:
            rels_root = ET.fromstring(injected[rels_name])
        elif rels_name in zin.namelist():
            rels_root = ET.fromstring(zin.read(rels_name))
        else:
            rels_root = ET.Element(f"{{{NS_REL}}}Relationships")
        existing_ids = {el.attrib.get("Id", "") for el in rels_root}
        idx = 1
        while f"rIdMintInk{idx}" in existing_ids:
            idx += 1
        rid = f"rIdMintInk{idx}"
        ET.SubElement(rels_root, f"{{{NS_REL}}}Relationship", Id=rid, Type=REL_IMAGE, Target=f"../media/mint_ink_session_slide_{page_num}.png")
        skip_names.add(rels_name)
        injected[rels_name] = ET.tostring(rels_root, encoding="utf-8", xml_declaration=True)

        # Update slide XML
        if slide_xml_name in injected:
            slide_root = ET.fromstring(injected[slide_xml_name])
        else:
            slide_root = ET.fromstring(zin.read(slide_xml_name))
        # Idempotencia: si la misma capa raster (mismos bytes y geometría)
        # ya existe como overlay Mint Ink en esta diapositiva, no volver a insertarla.
        # Esto evita que varios clics en Guardar acumulen imágenes idénticas.
        with open(png_path, "rb") as pf:
            candidate_png = pf.read()
        candidate_hash = hashlib.sha256(candidate_png).hexdigest()
        candidate_geometry = (x_emu, y_emu, cx_emu, cy_emu)
        rel_by_id_for_dedupe = {
            rel.attrib.get("Id"): rel for rel in list(rels_root)
        }
        duplicate_overlay = False
        for existing_pic in slide_root.findall(f".//{{{NS_P}}}pic"):
            existing_name_node = existing_pic.find(f".//{{{NS_P}}}cNvPr")
            existing_name = (
                existing_name_node.attrib.get("name", "")
                if existing_name_node is not None else ""
            )
            if not existing_name.startswith("MintInk_"):
                continue
            existing_blip = existing_pic.find(f".//{{{NS_A}}}blip")
            existing_rid = (
                existing_blip.attrib.get(f"{{{NS_R}}}embed")
                if existing_blip is not None else None
            )
            existing_rel = rel_by_id_for_dedupe.get(existing_rid)
            if existing_rel is None or existing_rel.attrib.get("Type") != REL_IMAGE:
                continue
            existing_target = existing_rel.attrib.get("Target", "")
            if existing_target.startswith("/"):
                existing_media = existing_target.lstrip("/")
            else:
                existing_media = posixpath.normpath(
                    posixpath.join(posixpath.dirname(slide_xml_name), existing_target)
                )
            if existing_media not in names:
                continue
            existing_hash = hashlib.sha256(zin.read(existing_media)).hexdigest()
            if existing_hash != candidate_hash:
                continue
            existing_xfrm = existing_pic.find(f".//{{{NS_A}}}xfrm")
            existing_off = (
                existing_xfrm.find(f"{{{NS_A}}}off")
                if existing_xfrm is not None else None
            )
            existing_ext = (
                existing_xfrm.find(f"{{{NS_A}}}ext")
                if existing_xfrm is not None else None
            )
            if existing_off is None or existing_ext is None:
                continue
            try:
                existing_geometry = (
                    int(existing_off.attrib.get("x", "0")),
                    int(existing_off.attrib.get("y", "0")),
                    int(existing_ext.attrib.get("cx", "0")),
                    int(existing_ext.attrib.get("cy", "0")),
                )
            except ValueError:
                continue
            if existing_geometry == candidate_geometry:
                duplicate_overlay = True
                break

        if duplicate_overlay:
            # El .rels se había preparado para la inserción; descartarlo también.
            for rel in list(rels_root):
                if rel.attrib.get("Id") == rid:
                    rels_root.remove(rel)
            injected[rels_name] = ET.tostring(
                rels_root, encoding="utf-8", xml_declaration=True
            )
            skip_names.add(rels_name)
            continue

        sp_tree = slide_root.find(f".//{{{NS_P}}}spTree")
        if sp_tree is not None:
            used_ids = set()
            for node in sp_tree.iter(f"{{{NS_P}}}cNvPr"):
                try:
                    used_ids.add(int(node.attrib.get("id", "0")))
                except ValueError:
                    pass
            new_id = 1
            while new_id in used_ids:
                new_id += 1
            pic = ET.Element(f"{{{NS_P}}}pic")
            nv_pic_pr = ET.SubElement(pic, f"{{{NS_P}}}nvPicPr")
            ET.SubElement(nv_pic_pr, f"{{{NS_P}}}cNvPr", id=str(new_id), name=f"MintInk_Current_{page_num}")
            c_nv_pic_pr = ET.SubElement(nv_pic_pr, f"{{{NS_P}}}cNvPicPr")
            ET.SubElement(c_nv_pic_pr, f"{{{NS_A}}}picLocks", noChangeAspect="1")
            ET.SubElement(nv_pic_pr, f"{{{NS_P}}}nvPr")

            blip_fill = ET.SubElement(pic, f"{{{NS_P}}}blipFill")
            ET.SubElement(blip_fill, f"{{{NS_A}}}blip", {f"{{{NS_R}}}embed": rid})
            stretch = ET.SubElement(blip_fill, f"{{{NS_A}}}stretch")
            ET.SubElement(stretch, f"{{{NS_A}}}fillRect")

            sp_pr = ET.SubElement(pic, f"{{{NS_P}}}spPr")
            xfrm = ET.SubElement(sp_pr, f"{{{NS_A}}}xfrm")
            ET.SubElement(xfrm, f"{{{NS_A}}}off", x=str(x_emu), y=str(y_emu))
            ET.SubElement(xfrm, f"{{{NS_A}}}ext", cx=str(cx_emu), cy=str(cy_emu))
            prst_geom = ET.SubElement(sp_pr, f"{{{NS_A}}}prstGeom", prst="rect")
            ET.SubElement(prst_geom, f"{{{NS_A}}}avLst")
            # extLst must remain the final child of p:spTree.
            ext_lst = sp_tree.find(f"{{{NS_P}}}extLst")
            insert_at = list(sp_tree).index(ext_lst) if ext_lst is not None else len(sp_tree)
            sp_tree.insert(insert_at, pic)

        skip_names.add(slide_xml_name)
        injected[slide_xml_name] = ET.tostring(slide_root, encoding="utf-8", xml_declaration=True)

        with open(png_path, "rb") as pf:
            injected[media_name] = pf.read()
        skip_names.add(media_name)

    # Repair legacy Mint Ink pictures whose relationship was lost by a
    # previous export. The picture name carries the original page number;
    # use it only as a fallback when its r:embed is currently unresolved.
    for page_num, slide_xml_name in slide_paths.items():
        if slide_xml_name not in names and slide_xml_name not in injected:
            continue
        slide_data = injected.get(slide_xml_name)
        if slide_data is None:
            slide_data = zin.read(slide_xml_name)
        slide_root = ET.fromstring(slide_data)
        rels_name = posixpath.join(posixpath.dirname(slide_xml_name), "_rels",
                                   posixpath.basename(slide_xml_name) + ".rels")
        rels_data = injected.get(rels_name)
        if rels_data is None:
            rels_data = zin.read(rels_name) if rels_name in names else None
        if rels_data is None:
            continue
        rels_root = ET.fromstring(rels_data)
        rel_by_id = {rel.attrib.get("Id"): rel for rel in list(rels_root)}
        changed = False
        for pic in slide_root.findall(f".//{{{NS_P}}}pic"):
            name = ""
            c_nv_pr = pic.find(f".//{{{NS_P}}}cNvPr")
            if c_nv_pr is not None:
                name = c_nv_pr.attrib.get("name", "")
            if not name.startswith("MintInk_"):
                continue
            blip = pic.find(f".//{{{NS_A}}}blip")
            if blip is None:
                continue
            embed = blip.attrib.get(f"{{{NS_R}}}embed")
            if not embed or embed in rel_by_id:
                continue
            try:
                original_page = int(name[len("MintInk_"):])
            except ValueError:
                continue
            candidate = f"mint_ink_slide_{original_page}.png"
            media_path = f"ppt/media/{candidate}"
            if media_path not in names and media_path not in injected:
                continue
            # Keep the exact r:embed value already stored in slide XML.
            rel = ET.SubElement(
                rels_root, f"{{{NS_REL}}}Relationship",
                Id=embed, Type=REL_IMAGE, Target=f"../media/{candidate}")
            rel_by_id[embed] = rel
            changed = True
        if changed:
            injected[rels_name] = ET.tostring(
                rels_root, encoding="utf-8", xml_declaration=True)
            skip_names.add(rels_name)

    # Ensure png ContentType exists
    ct_name = "[Content_Types].xml"
    if ct_name in injected:
        ct_root = ET.fromstring(injected[ct_name])
    else:
        ct_root = ET.fromstring(zin.read(ct_name))
    has_png = any(el.attrib.get("Extension", "").lower() == "png" for el in ct_root)
    if not has_png:
        ET.SubElement(ct_root, f"{{{NS_CT}}}Default",
                  Extension="png", ContentType="image/png") if not has_png else None
    skip_names.add(ct_name)
    # ElementTree usa un registro global de prefijos. El namespace por defecto
    # debe ser el de Content_Types al serializar este archivo; de lo contrario
    # genera ns0:Types, una forma que provocó errores al reabrir en Impress.
    ET.register_namespace("", NS_CT)
    injected[ct_name] = ET.tostring(ct_root, encoding="utf-8", xml_declaration=True)

    with zipfile.ZipFile(dst_pptx, "w", compression=zipfile.ZIP_DEFLATED) as zout:
        for item in zin.infolist():
            if item.filename in skip_names:
                continue
            zout.writestr(item, zin.read(item.filename))
        for name, data in injected.items():
            if isinstance(data, set):
                continue
            zout.writestr(name, data)

# Validate the generated package before reporting success.
with zipfile.ZipFile(dst_pptx, "r") as check:
    bad_member = check.testzip()
    if bad_member:
        raise RuntimeError(f"El PPTX generado contiene un miembro ZIP dañado: {bad_member}")

    output_names = set(check.namelist())
    # Every Mint Ink picture must resolve through a real relationship to an
    # existing media part. Do not report a successful export with invisible ink.
    for slide_xml_name in [n for n in output_names
                           if n.startswith("ppt/slides/") and n.endswith(".xml")]:
        slide_root = ET.fromstring(check.read(slide_xml_name))
        rels_name = posixpath.join(posixpath.dirname(slide_xml_name), "_rels",
                                   posixpath.basename(slide_xml_name) + ".rels")
        rel_by_id = {}
        if rels_name in output_names:
            rels_root = ET.fromstring(check.read(rels_name))
            rel_by_id = {rel.attrib.get("Id"): rel for rel in list(rels_root)}
        for pic in slide_root.findall(f".//{{{NS_P}}}pic"):
            c_nv_pr = pic.find(f".//{{{NS_P}}}cNvPr")
            pic_name = c_nv_pr.attrib.get("name", "") if c_nv_pr is not None else ""
            if not pic_name.startswith("MintInk_"):
                continue
            blip = pic.find(f".//{{{NS_A}}}blip")
            embed = blip.attrib.get(f"{{{NS_R}}}embed") if blip is not None else None
            rel = rel_by_id.get(embed)
            if rel is None or rel.attrib.get("Type") != REL_IMAGE:
                raise RuntimeError(
                    f"Anotación {pic_name} en {slide_xml_name} tiene una relación de imagen inexistente.")
            target = rel.attrib.get("Target", "")
            if not target or target.startswith("/"):
                media_path = target.lstrip("/")
            else:
                media_path = posixpath.normpath(
                    posixpath.join(posixpath.dirname(slide_xml_name), target))
            if media_path not in output_names:
                raise RuntimeError(
                    f"Anotación {pic_name} en {slide_xml_name} apunta a un archivo inexistente: {media_path}")

    # Comprobar que Content_Types conserva el namespace OOXML correcto y
    # usa namespace predeterminado (no ns0:Types), necesario para Impress.
    ct_data = check.read("[Content_Types].xml")
    ct_root_check = ET.fromstring(ct_data)
    if ct_root_check.tag != f"{{{NS_CT}}}Types":
        raise RuntimeError("[Content_Types].xml tiene un elemento raíz o namespace inválido.")
    if b'<Types xmlns="' + NS_CT.encode("ascii") + b'"' not in ct_data:
        raise RuntimeError(
            "[Content_Types].xml no quedó normalizado con namespace predeterminado."
        )

    # Parsear todos los XML y .rels del paquete.
    for xml_name in output_names:
        if xml_name.endswith(".xml") or xml_name.endswith(".rels"):
            try:
                ET.fromstring(check.read(xml_name))
            except ET.ParseError as exc:
                raise RuntimeError(
                    f"El XML {xml_name} no es válido: {exc}"
                )
)PY";

bool export_pptx(const PresentationSession& session,
                 const std::filesystem::path& output_path,
                 std::string* error_out) {
    const std::filesystem::path tmp_dir = make_export_temp_dir();
    auto cleanup = [&tmp_dir]() {
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);
    };

    nlohmann::json manifest;
    manifest["input"] = session.document().file_path;
    manifest["output"] = output_path.string();
    manifest["pages"] = nlohmann::json::object();
    manifest["slide_ids"] = session.host_slide_ids();

    for (const auto& [page_num, ann] : session.pages()) {
        const std::string key = std::to_string(page_num);
        // Página tocada pero sin trazos: incluirla para que el script elimine
        // cualquier overlay previo de esa página (y no toque las demás).
        if (ann.strokes.empty()) {
            manifest["pages"][key] = {{"empty", true}, {"slide_id", ann.slide_id}};
            continue;
        }

        const std::filesystem::path png_path = tmp_dir / ("slide_" + key + ".png");
        CairoRenderer::RenderedStrokesPng info{};
        std::string render_err;
        if (!CairoRenderer::render_transparent_strokes_png(
                ann.strokes, ann.ref_x, ann.ref_y, ann.ref_w, ann.ref_h,
                png_path, &info, &render_err)) {
            // Si no hay nada renderizable, tratar como página vacía tocada.
            if (render_err.find("No hay trazos") != std::string::npos ||
                render_err.find("fuera del área") != std::string::npos) {
                manifest["pages"][key] = {{"empty", true}, {"slide_id", ann.slide_id}};
                continue;
            }
            if (error_out) *error_out = render_err;
            cleanup();
            return false;
        }
        manifest["pages"][key] = {
            {"png", png_path.string()},
            {"x", info.image_x},
            {"y", info.image_y},
            {"w", info.image_w},
            {"h", info.image_h},
            {"ref_w", ann.ref_w},
            {"ref_h", ann.ref_h},
            {"slide_id", ann.slide_id}
        };
    }

    const std::filesystem::path manifest_path = tmp_dir / "manifest.json";
    const std::filesystem::path script_path = tmp_dir / "inject_pptx.py";
    {
        std::ofstream mf(manifest_path, std::ios::trunc);
        mf << manifest.dump(2);
    }
    {
        std::ofstream sf(script_path, std::ios::trunc);
        sf << kPptxInjectPythonScript;
    }

#ifdef _WIN32
    const std::string py_bin = "python";
#else
    const std::string py_bin = "python3";
#endif
    const std::string cmd = py_bin + " " + shell_quote(script_path.string()) + " " +
                            shell_quote(manifest_path.string());
    const int rc = std::system(cmd.c_str());
    cleanup();
    if (rc != 0) {
        if (error_out) *error_out = "No se pudo incrustar las anotaciones en el archivo .pptx.";
        return false;
    }
    return true;
}

bool export_pdf(const PresentationSession& session,
                const std::filesystem::path& output_path,
                std::string* error_out) {
    const std::filesystem::path tmp_dir = make_export_temp_dir();
    auto cleanup = [&tmp_dir]() {
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);
    };

    const std::filesystem::path overlay_pdf = tmp_dir / "overlay.pdf";
    int max_page = session.total_pages();
    for (const auto& [page_num, _] : session.pages()) {
        max_page = std::max(max_page, page_num);
    }
    if (max_page <= 0) max_page = 1;

    // Standard 16:9 presentation points (960x540 pt) or scaled per page ref_w/ref_h
    cairo_surface_t* pdf_surf = cairo_pdf_surface_create(overlay_pdf.string().c_str(), 960.0, 540.0);
    if (cairo_surface_status(pdf_surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(pdf_surf);
        cleanup();
        if (error_out) *error_out = "No se pudo crear el PDF temporal de anotaciones.";
        return false;
    }

    cairo_t* cr = cairo_create(pdf_surf);
    for (int p = 1; p <= max_page; ++p) {
        auto it = session.pages().find(p);
        if (it != session.pages().end() && !it->second.strokes.empty()) {
            const auto& ann = it->second;
            const double w_pt = 960.0;
            const double h_pt = 960.0 * (static_cast<double>(ann.ref_h) / static_cast<double>(std::max(1, ann.ref_w)));
            cairo_pdf_surface_set_size(pdf_surf, w_pt, h_pt);
            const double sx = w_pt / static_cast<double>(std::max(1, ann.ref_w));
            const double sy = h_pt / static_cast<double>(std::max(1, ann.ref_h));
            CairoRenderer::render_strokes_to_context(
                cr, ann.strokes,
                static_cast<double>(ann.ref_x), static_cast<double>(ann.ref_y),
                sx, sy);
        }
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(pdf_surf);

    const std::string qpdf_cmd = "qpdf " + shell_quote(session.document().file_path) +
                                 " --overlay " + shell_quote(overlay_pdf.string()) +
                                 " -- " + shell_quote(output_path.string());
    int rc = std::system(qpdf_cmd.c_str());
    cleanup();
    if (rc != 0) {
        if (error_out) {
            *error_out = "Se requiere 'qpdf' instalado para combinar las anotaciones en el PDF.";
        }
        return false;
    }
    return true;
}

}  // namespace

bool PresentationExporter::export_annotated(const PresentationSession& session,
                                            std::filesystem::path* out_path,
                                            std::string* error_out) {
    if (!session.has_document()) {
        if (error_out) *error_out = "No hay ningún documento detectado.";
        return false;
    }
    const bool has_touched_pages = !session.pages().empty();
    if (!has_touched_pages) {
        if (error_out) *error_out = "No hay trazos dibujados para guardar.";
        return false;
    }

    const std::filesystem::path target = session.annotated_output_path();
    std::error_code ec;
    const std::filesystem::path parent = target.parent_path().empty()
        ? std::filesystem::current_path(ec)
        : target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
    }

    const auto nonce = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tmp_target = parent / (target.filename().string() + ".mintink_tmp_" + nonce + target.extension().string());

    bool ok = false;
    if (session.document().format == DocumentFormat::PPTX) {
        ok = export_pptx(session, tmp_target, error_out);
    } else if (session.document().format == DocumentFormat::PDF) {
        ok = export_pdf(session, tmp_target, error_out);
    } else {
        if (error_out) *error_out = "Formato de documento no soportado.";
        return false;
    }

    if (!ok) {
        std::filesystem::remove(tmp_target, ec);
        return false;
    }

    // Never delete or overwrite the source until the completed temporary
    // package can be installed. If the target is locked (PowerPoint/Office),
    // leave it untouched and report the failure.
    const bool target_exists = std::filesystem::exists(target, ec);
    if (ec) {
        std::filesystem::remove(tmp_target, ec);
        if (error_out) *error_out = "No se pudo comprobar el archivo original antes de guardar.";
        return false;
    }

    if (!target_exists) {
        std::filesystem::rename(tmp_target, target, ec);
    } else {
        const std::filesystem::path backup = parent /
            (target.filename().string() + ".mintink_backup_" + nonce);
        std::filesystem::rename(target, backup, ec);
        if (!ec) {
            std::filesystem::rename(tmp_target, target, ec);
            if (ec) {
                // Roll back the original if installing the new file fails.
                std::error_code rollback_ec;
                std::filesystem::rename(backup, target, rollback_ec);
                if (rollback_ec && error_out) {
                    *error_out = "No se pudo instalar el PPTX y tampoco restaurar automáticamente el original. "
                                 "El respaldo está en: " + backup.string();
                }
            } else {
                std::error_code backup_ec;
                std::filesystem::remove(backup, backup_ec);
            }
        }
    }
    if (ec) {
        std::error_code cleanup_ec;
        std::filesystem::remove(tmp_target, cleanup_ec);
        if (error_out && error_out->empty()) {
            *error_out = "No se pudo reemplazar el archivo original. Puede estar abierto o bloqueado; "
                         "el original se conservó sin modificaciones.";
        }
        return false;
    }

    if (out_path) {
        *out_path = target;
    }
    return true;
}

}  // namespace mint_ink
