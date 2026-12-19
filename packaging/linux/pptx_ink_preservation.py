#!/usr/bin/env python3
"""Shared PPTX Mint Ink overlay preservation strategy.

The host editor owns normal presentation content. This module snapshots only
MintInk_ picture objects and their image parts, then restores them by the
presentation-level p:sldId identity after the host has saved.
"""
import os
import posixpath
import tempfile
import zipfile
import hashlib
import xml.etree.ElementTree as ET

P = "http://schemas.openxmlformats.org/presentationml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
REL = "http://schemas.openxmlformats.org/package/2006/relationships"
IMG = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/image"
CT = "http://schemas.openxmlformats.org/package/2006/content-types"

ET.register_namespace("p", P)
ET.register_namespace("a", A)
ET.register_namespace("r", R)
ET.register_namespace("", REL)


def _slide_map(package):
    presentation = ET.fromstring(package.read("ppt/presentation.xml"))
    rel_root = ET.fromstring(package.read("ppt/_rels/presentation.xml.rels"))
    rels = {node.attrib.get("Id"): node.attrib.get("Target")
            for node in rel_root}
    names = set(package.namelist())
    result = {}
    slide_list = presentation.find(f".//{{{P}}}sldId")
    for slide_id_node in presentation.findall(f".//{{{P}}}sldId"):
        slide_id = slide_id_node.attrib.get("id")
        rid = slide_id_node.attrib.get(f"{{{R}}}id")
        target = rels.get(rid)
        if not slide_id or not target:
            continue
        path = posixpath.normpath(
            target.lstrip("/") if target.startswith("/") else
            (target if target.startswith("ppt/") else posixpath.join("ppt", target))
        )
        if path in names:
            result[slide_id] = path
    return result


def _rels_path(slide_path):
    return posixpath.join(posixpath.dirname(slide_path), "_rels",
                          posixpath.basename(slide_path) + ".rels")


def _relationship_target(slide_path, target):
    if target.startswith("/"):
        return target.lstrip("/")
    return posixpath.normpath(posixpath.join(posixpath.dirname(slide_path), target))


def _overlay_fingerprint(picture, image_bytes):
    """Stable identity for an overlay, ignoring package-local IDs and names."""
    clone = ET.fromstring(ET.tostring(picture, encoding="utf-8"))
    for node in clone.iter(f"{{{P}}}cNvPr"):
        node.attrib.pop("id", None)
        node.attrib.pop("name", None)
    blip = clone.find(f".//{{{A}}}blip")
    if blip is not None:
        blip.attrib.pop(f"{{{R}}}embed", None)
    digest = hashlib.sha256()
    digest.update(ET.tostring(clone, encoding="utf-8"))
    digest.update(image_bytes)
    return digest.hexdigest()


def restore_mint_ink_overlays(backup_path, target_path):
    """Restore prior MintInk_ pictures into the host-saved PPTX atomically.

    Only overlays are copied. Host-edited slide content and all unrelated
    package parts remain those of target_path.
    """
    backup_path = os.path.abspath(backup_path)
    target_path = os.path.abspath(target_path)
    if backup_path == target_path:
        raise RuntimeError("La copia previa y el PPTX destino no pueden ser el mismo archivo.")

    fd, temporary = tempfile.mkstemp(
        prefix=".mintink-restore-", suffix=".pptx",
        dir=os.path.dirname(target_path) or "."
    )
    os.close(fd)
    try:
        with zipfile.ZipFile(backup_path, "r") as before, \
             zipfile.ZipFile(target_path, "r") as current:
            before_names = set(before.namelist())
            current_names = set(current.namelist())
            before_slides = _slide_map(before)
            current_slides = _slide_map(current)
            updates = {}
            media = {}
            preserved_count = 0
            unmatched_with_ink = []

            for slide_id, before_slide in before_slides.items():
                before_root = ET.fromstring(before.read(before_slide))
                ink_pictures = []
                for pic in before_root.findall(f".//{{{P}}}pic"):
                    nv = pic.find(f".//{{{P}}}cNvPr")
                    if nv is not None and nv.attrib.get("name", "").startswith("MintInk_"):
                        ink_pictures.append(pic)
                if not ink_pictures:
                    continue

                current_slide = current_slides.get(slide_id)
                if current_slide is None:
                    unmatched_with_ink.append(slide_id)
                    continue

                before_rels_name = _rels_path(before_slide)
                if before_rels_name not in before_names:
                    raise RuntimeError(
                        "Faltan las relaciones de una diapositiva con anotaciones: " +
                        before_slide
                    )
                before_rels_root = ET.fromstring(before.read(before_rels_name))
                before_rels = {node.attrib.get("Id"): node
                               for node in before_rels_root}

                current_rels_name = _rels_path(current_slide)
                if current_rels_name in current_names:
                    current_rels_root = ET.fromstring(current.read(current_rels_name))
                else:
                    current_rels_root = ET.Element(f"{{{REL}}}Relationships")
                used_rids = {node.attrib.get("Id") for node in current_rels_root}

                # A previous save may already have produced duplicate identical
                # Mint Ink pictures. Build a stable content identity (geometry +
                # image bytes) and restore each visual overlay only once.
                unique_pictures = []
                seen_fingerprints = set()
                for picture in ink_pictures:
                    blip = picture.find(f".//{{{A}}}blip")
                    old_rid = blip.attrib.get(f"{{{R}}}embed") if blip is not None else None
                    old_rel = before_rels.get(old_rid)
                    if old_rel is None or old_rel.attrib.get("Type") != IMG:
                        raise RuntimeError(
                            "Una anotación Mint Ink no tiene una relación de imagen válida."
                        )
                    source_media = _relationship_target(
                        before_slide, old_rel.attrib.get("Target", "")
                    )
                    if source_media not in before_names:
                        raise RuntimeError(
                            "No se encontró la imagen de una anotación Mint Ink: " +
                            source_media
                        )
                    image_bytes = before.read(source_media)
                    fingerprint = _overlay_fingerprint(picture, image_bytes)
                    if fingerprint in seen_fingerprints:
                        continue
                    seen_fingerprints.add(fingerprint)
                    unique_pictures.append((picture, source_media, image_bytes))

                current_root = ET.fromstring(current.read(current_slide))
                sp_tree = current_root.find(f".//{{{P}}}spTree")
                if sp_tree is None:
                    raise RuntimeError("La diapositiva destino no contiene p:spTree.")

                # Replace existing overlays; never duplicate them on repeated saves.
                changed = False
                for existing in list(sp_tree.findall(f"{{{P}}}pic")):
                    nv = existing.find(f".//{{{P}}}cNvPr")
                    if nv is not None and nv.attrib.get("name", "").startswith("MintInk_"):
                        sp_tree.remove(existing)
                        changed = True

                for pic_index, (picture, source_media, image_bytes) in enumerate(unique_pictures, 1):
                    blip = picture.find(f".//{{{A}}}blip")
                    if blip is None:
                        continue

                    ext = os.path.splitext(source_media)[1] or ".bin"
                    media_name = (
                        "ppt/media/mint_ink_preserved_" +
                        str(slide_id) + "_" + str(pic_index) + ext
                    )
                    # Keep package names unique even if a prior interrupted run left one.
                    suffix = 1
                    while media_name in current_names or media_name in media:
                        media_name = (
                            "ppt/media/mint_ink_preserved_" +
                            str(slide_id) + "_" + str(pic_index) + "_" +
                            str(suffix) + ext
                        )
                        suffix += 1
                    media[media_name] = image_bytes

                    new_rid = "rIdMintInkPreserved" + str(slide_id) + "_" + str(pic_index)
                    while new_rid in used_rids:
                        new_rid += "x"
                    used_rids.add(new_rid)
                    ET.SubElement(
                        current_rels_root, f"{{{REL}}}Relationship",
                        Id=new_rid, Type=IMG,
                        Target="../media/" + posixpath.basename(media_name)
                    )

                    clone = ET.fromstring(ET.tostring(picture, encoding="utf-8"))
                    clone_blip = clone.find(f".//{{{A}}}blip")
                    clone_blip.set(f"{{{R}}}embed", new_rid)
                    clone_nv = clone.find(f".//{{{P}}}cNvPr")
                    # Historical overlays must not be mistaken for the
                    # current session layer by PresentationExporter, which
                    # replaces MintInk_Current_* on touched pages.
                    clone_nv.set(
                        "name",
                        "MintInk_Preserved_" + str(slide_id) + "_" + str(pic_index)
                    )
                    existing_ids = []
                    for node in sp_tree.iter(f"{{{P}}}cNvPr"):
                        try:
                            existing_ids.append(int(node.attrib.get("id", "0")))
                        except ValueError:
                            pass
                    clone_nv.set("id", str(max(existing_ids + [1]) + 1))
                    ext_list = sp_tree.find(f"{{{P}}}extLst")
                    insert_at = list(sp_tree).index(ext_list) if ext_list is not None else len(sp_tree)
                    sp_tree.insert(insert_at, clone)
                    preserved_count += 1
                    changed = True

                if changed:
                    updates[current_slide] = ET.tostring(
                        current_root, encoding="utf-8", xml_declaration=True
                    )
                    updates[current_rels_name] = ET.tostring(
                        current_rels_root, encoding="utf-8", xml_declaration=True
                    )

            if unmatched_with_ink:
                raise RuntimeError(
                    "Impress cambió la identidad de diapositivas que contenían trazos "
                    "antiguos; se cancela la restauración para evitar perderlos. "
                    "IDs sin correspondencia: " + ", ".join(unmatched_with_ink)
                )

            if media:
                ct_root = ET.fromstring(current.read("[Content_Types].xml"))
                if not any(node.attrib.get("Extension", "").lower() == "png"
                           for node in ct_root):
                    ET.SubElement(ct_root, f"{{{CT}}}Default",
                                  Extension="png", ContentType="image/png")
                ET.register_namespace("", CT)
                updates["[Content_Types].xml"] = ET.tostring(
                    ct_root, encoding="utf-8", xml_declaration=True
                )

            with zipfile.ZipFile(temporary, "w", zipfile.ZIP_DEFLATED) as output:
                output.comment = current.comment
                for item in current.infolist():
                    if item.filename not in updates and item.filename not in media:
                        output.writestr(item, current.read(item.filename))
                for name, data in updates.items():
                    output.writestr(name, data)
                for name, data in media.items():
                    output.writestr(name, data)

        with zipfile.ZipFile(temporary, "r") as check:
            bad_member = check.testzip()
            if bad_member:
                raise RuntimeError("El PPTX restaurado contiene un miembro ZIP dañado: " + bad_member)
            for name in check.namelist():
                if name.endswith(".xml") or name.endswith(".rels"):
                    ET.fromstring(check.read(name))
        os.replace(temporary, target_path)
        return preserved_count
    except Exception:
        try:
            os.unlink(temporary)
        except OSError:
            pass
        raise
