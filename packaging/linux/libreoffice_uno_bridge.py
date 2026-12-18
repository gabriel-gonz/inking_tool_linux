#!/usr/bin/env python3
"""Small JSON bridge to the active LibreOffice Impress instance via UNO."""

import argparse
import json
import os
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

    pages = doc.getDrawPages()
    total = pages.getCount()
    if total < 1:
        emit({"ok": False, "error": "La presentación no contiene diapositivas."}, 7)

    controller = doc.getCurrentController()
    current_page = controller.getCurrentPage()
    active_index = -1
    ids = []
    for index in range(total):
        page = pages.getByIndex(index)
        # DrawPage.Name is persisted by Impress and follows the page when
        # slides are reordered. Validate uniqueness before exposing it as ID.
        page_name = str(page.getPropertyValue("Name"))
        if not page_name:
            emit({"ok": False, "error": "Impress devolvió una diapositiva sin identidad."}, 8)
        ids.append("lo:" + page_name)
        if page_name == str(current_page.getPropertyValue("Name")):
            active_index = index

    if len(set(ids)) != len(ids) or active_index < 0:
        emit({"ok": False, "error": "No se pudo identificar inequívocamente la diapositiva activa."}, 9)

    emit({
        "ok": True,
        "path": actual_path,
        "active_slide": active_index + 1,
        "total_slides": total,
        "slide_ids": ids,
    })


def save(uno, doc, expected_path):
    actual_path = system_path(uno, doc)
    expected = str(Path(expected_path).resolve(strict=False))
    if os.path.normcase(actual_path) != os.path.normcase(expected):
        emit({"ok": False, "error": "Se rechazó el guardado: el documento activo no coincide."}, 10)
    doc.store()
    emit({"ok": True, "path": actual_path})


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
