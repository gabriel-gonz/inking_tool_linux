#!/usr/bin/env python3
"""Small JSON bridge to the active LibreOffice Impress instance via UNO."""

import argparse
import json
import os
import uuid
import socket
import sys
from pathlib import Path


def emit(payload, exit_code=0):
    json.dump(payload, sys.stdout, ensure_ascii=False)
    sys.stdout.write("\n")
    raise SystemExit(exit_code)


def connect(port):
    # Fail fast when LibreOffice was not started with --accept.
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=0.35):
            pass
    except OSError as exc:
        emit({"ok": False, "error": (
            "No hay un listener UNO en 127.0.0.1:%d. Cierra LibreOffice y "
            "vuelve a iniciarlo con el parámetro --accept indicado en "
            "packaging/linux/README-libreoffice-uno.md. (%s)"
            % (port, exc)
        )}, 3)

    try:
        import uno
        from com.sun.star.connection import NoConnectException  # noqa: F401
        from com.sun.star.beans import PropertyValue  # noqa: F401
    except Exception as exc:
        emit({"ok": False, "error": (
            "No se pudo importar pyuno. Instala el paquete python3-uno "
            "correspondiente a tu versión de LibreOffice. (%s)" % exc
        )}, 4)

    local_ctx = uno.getComponentContext()
    resolver = local_ctx.ServiceManager.createInstanceWithContext(
        "com.sun.star.bridge.UnoUrlResolver", local_ctx
    )
    ctx = resolver.resolve(
        "uno:socket,host=127.0.0.1,port=%d;urp;StarOffice.ComponentContext" % port
    )
    desktop = ctx.ServiceManager.createInstanceWithContext(
        "com.sun.star.frame.Desktop", ctx
    )
    doc = desktop.getCurrentComponent()
    if doc is None or not doc.supportsService("com.sun.star.presentation.PresentationDocument"):
        emit({"ok": False, "error": "La ventana activa de LibreOffice no contiene una presentación Impress."}, 5)
    return uno, doc


def system_path(uno, doc):
    url = doc.getURL()
    if not url:
        raise RuntimeError("La presentación aún no tiene una ruta local; guárdala primero.")
    return str(Path(uno.fileUrlToSystemPath(url)).resolve(strict=False))


def inspect(uno, doc, expected_path):
    actual_path = system_path(uno, doc)
    expected = str(Path(expected_path).resolve(strict=False))
    if os.path.normcase(actual_path) != os.path.normcase(expected):
        emit({"ok": False, "error": "El documento activo no coincide con el PPTX detectado."}, 6)

    ids, active_index = get_slide_identity_sequence(uno, doc)
    emit({
        "ok": True,
        "path": actual_path,
        "active_slide": active_index + 1,
        "total_slides": len(ids),
        "slide_ids": ids,
    })


def get_slide_identity_sequence(uno, doc):
    """Return a complete, unique UUID sequence and the active page index."""
    pages = doc.getDrawPages()
    total = pages.getCount()
    if total < 1:
        raise RuntimeError("La presentación no contiene diapositivas.")

    ids = []
    attr_name = "mintink:slide-id"
    for index in range(total):
        page = pages.getByIndex(index)
        attrs = page.getPropertyValue("UserDefinedAttributes")
        if attrs.hasByName(attr_name):
            attribute = attrs.getByName(attr_name)
        else:
            attribute = uno.createUnoStruct("com.sun.star.xml.AttributeData")
            attribute.Namespace = "https://mint-ink-toolbar.local/ns"
            attribute.Type = "CDATA"
            attribute.Value = str(uuid.uuid4())
            attrs.insertByName(attr_name, attribute)
            page.setPropertyValue("UserDefinedAttributes", attrs)
            attrs = page.getPropertyValue("UserDefinedAttributes")
            if not attrs.hasByName(attr_name):
                raise RuntimeError(
                    "Impress no permitió guardar la identidad persistente de una diapositiva."
                )
            attribute = attrs.getByName(attr_name)

        slide_id = str(attribute.Value).strip()
        if not slide_id:
            raise RuntimeError("Impress devolvió una identidad vacía.")
        ids.append("lo:" + slide_id)

    controller = doc.getCurrentController()
    current_page = controller.getCurrentPage()
    current_attrs = current_page.getPropertyValue("UserDefinedAttributes")
    if not current_attrs.hasByName(attr_name):
        raise RuntimeError("La diapositiva activa no tiene una identidad persistente.")
    current_id = "lo:" + str(current_attrs.getByName(attr_name).Value)
    try:
        active_index = ids.index(current_id)
    except ValueError:
        raise RuntimeError(
            "La identidad de la diapositiva activa no coincide con ninguna página del documento."
        )

    if len(set(ids)) != len(ids):
        raise RuntimeError("Impress devolvió identidades duplicadas para las diapositivas.")
    return ids, active_index



def repair_ooxml_mc_requires_prefixes(pptx_path):
    """Repair namespace prefixes used as QNames in mc:Choice/@Requires.

    LibreOffice can rename an extension namespace declaration (p14 -> ns4)
    without updating the QName stored in Requires. If no alias remains, restore
    the known p14/p15 declaration on the document root.
    """
    import re
    import tempfile
    import zipfile

    known_uris = {
        "p14": "http://schemas.microsoft.com/office/powerpoint/2010/main",
        "p15": "http://schemas.microsoft.com/office/powerpoint/2012/main",
    }
    xmlns_re = re.compile(
        rb'xmlns:([A-Za-z_][A-Za-z0-9_.-]*)\s*=\s*(["\'])(.*?)\2',
        re.DOTALL,
    )
    choice_re = re.compile(
        rb'((?:[A-Za-z_][A-Za-z0-9_.-]*:)?Choice\b[^>]*?\bRequires\s*=\s*)(["\'])(.*?)\2',
        re.DOTALL,
    )
    root_re = re.compile(rb'<(?!\?|!)([A-Za-z_][A-Za-z0-9_.:-]*)\b')

    source_path = os.path.abspath(pptx_path)
    directory = os.path.dirname(source_path) or "."
    fd, temporary_path = tempfile.mkstemp(
        prefix=".mintink-ooxml-", suffix=".pptx", dir=directory
    )
    os.close(fd)

    changed_entries = 0
    try:
        with zipfile.ZipFile(source_path, "r") as source:
            with zipfile.ZipFile(temporary_path, "w") as target:
                target.comment = source.comment
                for item in source.infolist():
                    data = source.read(item.filename)
                    if item.filename == "[Content_Types].xml":
                        # LibreOffice may serialize the package content-types
                        # vocabulary with a generated prefix (for example
                        # ns0:Types). Normalize it to the default namespace:
                        # this representation is accepted by Impress when
                        # reopening the PPTX.
                        content_types_uri = (
                            b"http://schemas.openxmlformats.org/package/2006/content-types"
                        )
                        prefixed_ns = re.search(
                            rb'xmlns:([A-Za-z_][A-Za-z0-9_.-]*)\s*=\s*(["\'])'
                            + re.escape(content_types_uri) + rb'\2',
                            data,
                        )
                        if prefixed_ns:
                            prefix = prefixed_ns.group(1)
                            tag_prefix_re = re.compile(
                                rb'(<\/?)' + re.escape(prefix) +
                                rb':([A-Za-z_][A-Za-z0-9_.-]*)'
                            )
                            data = tag_prefix_re.sub(rb'\1' + rb'\2', data)
                            declaration_re = re.compile(
                                rb'\s+xmlns:' + re.escape(prefix) +
                                rb'\s*=\s*(["\'])' +
                                re.escape(content_types_uri) + rb'\1'
                            )
                            data = declaration_re.sub(
                                lambda match: b' xmlns=' + match.group(1) +
                                content_types_uri + match.group(1),
                                data,
                                count=1,
                            )

                    if item.filename.endswith(".xml"):
                        declarations = {
                            match.group(1).decode("ascii"):
                                match.group(3).decode("utf-8")
                            for match in xmlns_re.finditer(data)
                        }
                        uri_to_prefix = {
                            uri: prefix for prefix, uri in declarations.items()
                        }
                        additions = set()

                        def repair_requires(match):
                            try:
                                tokens = match.group(3).decode("ascii").split()
                            except UnicodeDecodeError:
                                return match.group(0)

                            repaired = []
                            changed = False
                            for token in tokens:
                                if token in declarations:
                                    repaired.append(token)
                                    continue

                                uri = known_uris.get(token)
                                if uri is None:
                                    repaired.append(token)
                                    continue

                                replacement_prefix = uri_to_prefix.get(uri)
                                if replacement_prefix:
                                    repaired.append(replacement_prefix)
                                else:
                                    # Restore the canonical prefix if LibreOffice
                                    # removed every declaration for this namespace.
                                    additions.add(token)
                                    repaired.append(token)
                                changed = changed or (not replacement_prefix or replacement_prefix != token)

                            if not changed:
                                return match.group(0)
                            value = " ".join(repaired).encode("ascii")
                            return (
                                match.group(1) + match.group(2) + value +
                                match.group(2)
                            )

                        updated = choice_re.sub(repair_requires, data)
                        if additions:
                            root_match = root_re.search(updated)
                            if root_match is None:
                                raise RuntimeError(
                                    "No se encontró el elemento raíz en %s" %
                                    item.filename
                                )
                            declarations_text = b"".join(
                                b' xmlns:' + prefix.encode("ascii") +
                                b'="' + known_uris[prefix].encode("ascii") + b'"'
                                for prefix in sorted(additions)
                            )
                            insert_at = root_match.end()
                            updated = (
                                updated[:insert_at] + declarations_text +
                                updated[insert_at:]
                            )

                        if updated != data:
                            data = updated
                            changed_entries += 1
                    target.writestr(item, data)

        with zipfile.ZipFile(temporary_path, "r") as check:
            bad_entry = check.testzip()
            if bad_entry is not None:
                raise RuntimeError(
                    "El PPTX temporal quedó dañado en la entrada %s" % bad_entry
                )

        if changed_entries:
            os.replace(temporary_path, source_path)
        else:
            os.unlink(temporary_path)
        return changed_entries
    except Exception:
        try:
            os.unlink(temporary_path)
        except OSError:
            pass
        raise


def save(uno, doc, expected_path):
    import shutil
    import tempfile

    actual_path = system_path(uno, doc)
    expected = str(Path(expected_path).resolve(strict=False))
    if os.path.normcase(actual_path) != os.path.normcase(expected):
        emit({"ok": False, "error": "Se rechazó el guardado: el documento activo no coincide."}, 10)

    # Snapshot the PPTX before Impress serializes it. Some Impress versions
    # drop custom Mint Ink pictures while storing the presentation.
    backup_fd, backup_path = tempfile.mkstemp(
        prefix="mintink-impress-before-", suffix=".pptx"
    )
    os.close(backup_fd)
    try:
        shutil.copy2(actual_path, backup_path)
    except Exception as exc:
        try:
            os.unlink(backup_path)
        except OSError:
            pass
        emit({"ok": False, "error": (
            "No se pudo crear la copia previa para conservar los trazos "
            "antiguos: %s" % exc
        )}, 12)

    try:
        # The source PPTX on disk represents the last persisted slide order.
        # Capture the live UNO sequence before and after store; the new order
        # is authoritative for the target package. The source sequence is read
        # from persisted Mint Ink metadata by the preservation module.
        target_slide_ids, _ = get_slide_identity_sequence(uno, doc)
        doc.store()
        repaired = repair_ooxml_mc_requires_prefixes(actual_path)
        stored_slide_ids, _ = get_slide_identity_sequence(uno, doc)
        if stored_slide_ids != target_slide_ids:
            raise RuntimeError(
                "El orden o la identidad de las diapositivas cambió durante doc.store(); "
                "se cancela la restauración para evitar mezclar anotaciones."
            )

        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from pptx_ink_preservation import restore_mint_ink_overlays
        restored = restore_mint_ink_overlays(
            backup_path, actual_path,
            target_slide_ids=stored_slide_ids
        )
    except Exception as exc:
        emit({"ok": False, "error": (
            "Impress guardó el documento, pero no se pudieron conservar "
            "los trazos antiguos de Mint Ink: %s" % exc
        )}, 13)
    finally:
        try:
            os.unlink(backup_path)
        except OSError:
            pass

    emit({
        "ok": True,
        "path": actual_path,
        "repaired_xml_parts": repaired,
        "restored_ink_objects": restored,
    })


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("action", choices=("inspect", "save"))
    parser.add_argument("--expected-path", required=True)
    parser.add_argument("--port", type=int, default=2002)
    args = parser.parse_args()

    try:
        uno, doc = connect(args.port)
        if args.action == "inspect":
            inspect(uno, doc, args.expected_path)
        else:
            save(uno, doc, args.expected_path)
    except SystemExit:
        raise
    except Exception as exc:
        emit({"ok": False, "error": "Error UNO: %s" % exc}, 11)


if __name__ == "__main__":
    main()
