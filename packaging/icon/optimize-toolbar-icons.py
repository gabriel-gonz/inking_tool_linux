#!/usr/bin/env python3
"""Genera versiones ligeras de los iconos de la barra flotante.

Los PNG de origen son ilustraciones grandes (hasta 1024x1024, ~2 MB cada una),
pero en la barra se muestran a 28 px. Este script recorta el margen
transparente, encaja el dibujo al 92 % del lienzo y guarda copias de 64x64 en
`assets/icons/`, que es lo que la aplicación carga y lo que se incluye en el
.deb / ZIP de Windows.

Por defecto usa la variante mixta (v2 + v3); las variantes completas siguen
disponibles con `--variant`.

Uso (desde la raíz del repositorio):

    python3 packaging/icon/optimize-toolbar-icons.py            # mixta (v2 + v3)
    python3 packaging/icon/optimize-toolbar-icons.py --variant 3  # variante 3
    python3 packaging/icon/optimize-toolbar-icons.py --variant 2  # variante 2
    python3 packaging/icon/optimize-toolbar-icons.py --variant 1  # variante 1

Requiere Pillow (`python3-pil` en Linux Mint/Ubuntu, `python -m pip install Pillow`).
"""

from __future__ import annotations

import argparse
import pathlib

from PIL import Image

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
ASSETS = REPO_ROOT / "assets"
OUTPUT = ASSETS / "icons"

# 64 px cubre 28 px lógicos con escala 2x (HiDPI) y mantiene el paquete ligero.
TARGET_SIZE = 64
# Margen uniforme alrededor del contenido recortado (4 % por lado).
CONTENT_MARGIN_RATIO = 0.04
# Alpha mínimo para considerar que un píxel forma parte del dibujo. Incluye
# los bordes suavizados pero ignora halos casi transparentes.
ALPHA_THRESHOLD = 8

# Nombres de destino que usa la barra -> archivo de origen de cada variante.
V1_SOURCES = {
    name: f"v1/{name}"
    for name in (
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
}

V2_SOURCES = {
    "normal-pointer.png": "v2/icon-normal-pointerv2.png",
    "laser.png": "v2/icon-laserv2.png",
    "icon-pencil.png": "v2/icon-pencilv2.png",
    "highlighter.png": "v2/icon-highlighterv2.png",
    "eraser.png": "v2/icon-eraserv2.png",
    "palette.png": "v2/icon-palettev2.png",
    "icon-undo.png": "v2/icon-undov2.png",
    "icon-redo.png": "v2/icon-redov2.png",
    "icon-clean-canvas.png": "v2/icon-clean-canvasv2.png",
    "icon-back-slide.png": "v2/icon-back-slidev2.png",
    "icon-next-slide.png": "v2/icon-next-slidev2.png",
    "icon-capture.png": "v2/icon-capturev2.png",
    "icon-play-timer.png": "v2/icon-play-timerv2.png",
    "icon-reset-timer.png": "v2/icon-reset-timerv2.png",
    "icon-timer.png": "v2/icon-timerv2.png",
    "icon-rotate.png": "v2/icon-rotatev2.png",
    "icon-close.png": "v2/icon-closev2.png",
}

V3_SOURCES = {
    "normal-pointer.png": "v3/01_puntero_normal.png",
    "laser.png": "v3/02_puntero_laser.png",
    "icon-pencil.png": "v3/03_pluma.png",
    "highlighter.png": "v3/04_resaltador.png",
    "eraser.png": "v3/05_borrador_trazo.png",
    "palette.png": "v3/06_paleta_colores.png",
    "icon-undo.png": "v3/07_deshacer.png",
    "icon-redo.png": "v3/08_rehacer.png",
    "icon-clean-canvas.png": "v3/09_borrar_lienzo.png",
    "icon-back-slide.png": "v3/10_retroceder_diapositiva.png",
    "icon-next-slide.png": "v3/11_avanzar_diapositiva.png",
    "icon-capture.png": "v3/12_captura_pantalla.png",
    "icon-play-timer.png": "v3/14_play_cronometro.png",
    "icon-reset-timer.png": "v3/15_reiniciar_cronometro.png",
    "icon-timer.png": "v3/13_cronometro.png",
    "icon-rotate.png": "v3/16_rotar_barra.png",
    "icon-close.png": "v3/17_cerrar_barra.png",
}

SOURCE_MAPS = {"1": V1_SOURCES, "2": V2_SOURCES, "3": V3_SOURCES}

# La variante 3 recorta la base de los 9 primeros dibujos (objetos 3D), así que
# se combinan con la variante 2, que los tiene completos.
MIXED_SOURCES = {
    **{name: V2_SOURCES[name] for name in list(V2_SOURCES)[:9]},
    **{name: V3_SOURCES[name] for name in list(V3_SOURCES)[9:]},
}
SOURCE_MAPS["mixed"] = MIXED_SOURCES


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


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--variant",
        choices=tuple(SOURCE_MAPS),
        default="mixed",
        help="variante de los iconos de origen (por defecto: mixta, v2 + v3)",
    )
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    OUTPUT.mkdir(parents=True, exist_ok=True)

    missing = []
    total = 0
    sources = SOURCE_MAPS[args.variant]
    for name in sources:
        relative = sources[name]
        source = ASSETS / relative
        if not source.is_file():
            missing.append(relative)
            continue

        with Image.open(source) as image:
            icon = fit_to_canvas(image.convert("RGBA"))
            destination = OUTPUT / name
            icon.save(destination, format="PNG", optimize=True, compress_level=9)
            size = destination.stat().st_size
            total += size
            print(f"  {name}: {size / 1024:.1f} KB")

    if missing:
        raise SystemExit(
            "Faltan iconos de origen en assets/: " + ", ".join(missing)
        )

    label = {"mixed": "mixta (v2 + v3)"}.get(args.variant, f"variante {args.variant}")
    print(
        f"\n{len(sources)} iconos de la {label} generados en "
        f"{OUTPUT} ({total / 1024:.1f} KB en total)"
    )


if __name__ == "__main__":
    main()
