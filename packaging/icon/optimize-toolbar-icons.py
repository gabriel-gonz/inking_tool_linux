#!/usr/bin/env python3
"""Genera versiones ligeras de los iconos de la barra flotante.

Los PNG originales de `assets/` son ilustraciones de 1024x1024 (~2 MB cada
una), pero en la barra se muestran a 24 px. Este script crea copias de 96x96
en `assets/icons/`, que es lo que la aplicación carga y lo que se incluye en
el .deb / ZIP de Windows.

Uso (desde la raíz del repositorio):

    python3 packaging/icon/optimize-toolbar-icons.py

Requiere Pillow (`python3-pil` en Linux Mint/Ubuntu, `python -m pip install Pillow`).
"""

from __future__ import annotations

import pathlib

from PIL import Image

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
ASSETS = REPO_ROOT / "assets"
OUTPUT = ASSETS / "icons"

# 96 px cubre pantallas HiDPI (28 px lógicos x 3 de escala) con margen.
TARGET_SIZE = 96
# Margen uniforme alrededor del contenido recortado (4 % por lado).
CONTENT_MARGIN_RATIO = 0.04
# Alpha mínimo para considerar que un píxel forma parte del dibujo. Incluye
# los bordes suavizados pero ignora halos casi transparentes.
ALPHA_THRESHOLD = 8

TOOLBAR_ICONS = (
    "normal-pointer.png",
    "laser.png",
    "icon-pencil.png",
    "highlighter.png",
    "eraser.png",
    "palette.png",
    "icon-undo.png",
    "icon-redo.png",
    "icon-clean-canvas.png",
    "icon-back-slide.png",
    "icon-next-slide.png",
    "icon-capture.png",
    "icon-play-timer.png",
    "icon-reset-timer.png",
    "icon-timer.png",
    "icon-rotate.png",
    "icon-close.png",
)


def fit_to_canvas(image: Image.Image) -> Image.Image:
    """Recorta el margen transparente y encaja el dibujo en un lienzo cuadrado."""
    alpha = image.getchannel("A").point(
        lambda value: 255 if value >= ALPHA_THRESHOLD else 0
    )
    bbox = alpha.getbbox()
    if bbox:
        image = image.crop(bbox)

    margin = round(TARGET_SIZE * CONTENT_MARGIN_RATIO)
    inner = TARGET_SIZE - 2 * margin
    scale = min(inner / image.width, inner / image.height)
    width = max(1, round(image.width * scale))
    height = max(1, round(image.height * scale))
    scaled = image.resize((width, height), Image.Resampling.LANCZOS)

    canvas = Image.new("RGBA", (TARGET_SIZE, TARGET_SIZE), (0, 0, 0, 0))
    canvas.alpha_composite(
        scaled, ((TARGET_SIZE - width) // 2, (TARGET_SIZE - height) // 2)
    )
    return canvas


def main() -> None:
    OUTPUT.mkdir(parents=True, exist_ok=True)

    missing = []
    total = 0
    for name in TOOLBAR_ICONS:
        source = ASSETS / name
        if not source.is_file():
            missing.append(name)
            continue

        with Image.open(source) as image:
            icon = fit_to_canvas(image.convert("RGBA"))
            destination = OUTPUT / name
            icon.save(destination, format="PNG", optimize=True)
            size = destination.stat().st_size
            total += size
            print(f"  {name}: {size / 1024:.1f} KB")

    if missing:
        raise SystemExit(
            "Faltan iconos de origen en assets/: " + ", ".join(missing)
        )

    print(
        f"\n{len(TOOLBAR_ICONS)} iconos generados en {OUTPUT} "
        f"({total / 1024:.1f} KB en total)"
    )


if __name__ == "__main__":
    main()
