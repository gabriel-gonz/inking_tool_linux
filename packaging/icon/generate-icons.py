#!/usr/bin/env python3
"""Genera los iconos raster de Mint Ink Toolbar a partir del diseño de `assets/icon.svg`.

Uso (desde la raíz del repositorio):

    python3 packaging/icon/generate-icons.py

Produce:
    assets/icon-512.png          (captura/tiendas)
    assets/icon-256.png          (instalación en hicolor 256x256)
    assets/mint-ink-toolbar.ico  (icono del .exe y del instalador NSIS)

Requiere Pillow (`python3-pil` en Linux Mint/Ubuntu, `python -m pip install Pillow`).
"""

from __future__ import annotations

import pathlib

from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
ASSETS = REPO_ROOT / "assets"

# Resolución de trabajo: se dibuja a 4x para que el suavizado sea limpio.
BASE = 1024
SS = 4
W = BASE * SS

TOP_COLOR = (22, 180, 140)      # #16B48C
BOTTOM_COLOR = (10, 87, 72)     # #0A5748
NIB_COLOR = (246, 251, 248)     # #F6FBF8
SHADOW_COLOR = (3, 49, 42)      # #03312A


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def mix(c1: tuple[int, int, int], c2: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    return tuple(round(lerp(c1[i], c2[i], t)) for i in range(3))


def cubic(p0, p1, p2, p3, steps: int) -> list[tuple[float, float]]:
    """Muestrea una curva cúbica de Bézier."""
    points = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        x = u**3 * p0[0] + 3 * u**2 * t * p1[0] + 3 * u * t**2 * p2[0] + t**3 * p3[0]
        y = u**3 * p0[1] + 3 * u**2 * t * p1[1] + 3 * u * t**2 * p2[1] + t**3 * p3[1]
        points.append((x, y))
    return points


def quadratic(p0, p1, p2, steps: int) -> list[tuple[float, float]]:
    """Muestrea una curva cuadrática de Bézier."""
    points = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        x = u**2 * p0[0] + 2 * u * t * p1[0] + t**2 * p2[0]
        y = u**2 * p0[1] + 2 * u * t * p1[1] + t**2 * p2[1]
        points.append((x, y))
    return points


def background() -> Image.Image:
    gradient = Image.new("RGBA", (1, W))
    for y in range(W):
        color = mix(TOP_COLOR, BOTTOM_COLOR, y / (W - 1))
        gradient.putpixel((0, y), (*color, 255))
    gradient = gradient.resize((W, W), Image.Resampling.BILINEAR)

    mask = Image.new("L", (W, W), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        (0, 0, W - 1, W - 1), radius=round(0.22 * W), fill=255
    )
    canvas = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    canvas.paste(gradient, (0, 0), mask)
    return canvas


def nib_mask() -> Image.Image:
    """Silueta blanca de la plumilla, con el respiradero y la ranura recortados."""
    left_top = (0.350 * W, 0.280 * W)
    right_top = (0.650 * W, 0.280 * W)
    tip = (0.500 * W, 0.870 * W)

    left = cubic(left_top, (0.345 * W, 0.550 * W), (0.455 * W, 0.720 * W), tip, 220)
    right = cubic(right_top, (0.655 * W, 0.550 * W), (0.545 * W, 0.720 * W), tip, 220)
    top = quadratic(left_top, (0.500 * W, 0.185 * W), right_top, 90)

    outline = left + right[::-1][1:] + top[::-1][1:]

    mask = Image.new("L", (W, W), 0)
    draw = ImageDraw.Draw(mask)
    draw.polygon(outline, fill=255)

    # Respiradero
    vent_center = (0.500 * W, 0.530 * W)
    vent_radius = 0.048 * W
    draw.ellipse(
        (
            vent_center[0] - vent_radius,
            vent_center[1] - vent_radius,
            vent_center[0] + vent_radius,
            vent_center[1] + vent_radius,
        ),
        fill=0,
    )

    # Ranura central
    slit_width = 0.014 * W
    slit_top = vent_center[1] + vent_radius * 1.15
    slit_bottom = tip[1] - 0.030 * W
    draw.rectangle(
        (vent_center[0] - slit_width / 2, slit_top, vent_center[0] + slit_width / 2, slit_bottom),
        fill=0,
    )
    draw.ellipse(
        (
            vent_center[0] - slit_width / 2,
            slit_bottom - slit_width / 2,
            vent_center[0] + slit_width / 2,
            slit_bottom + slit_width / 2,
        ),
        fill=0,
    )
    return mask


def render() -> Image.Image:
    canvas = background()
    mask = nib_mask()

    # Sombra suave bajo la plumilla
    shadow = mask.transform(
        (W, W),
        Image.Transform.AFFINE,
        (1, 0, -0.012 * W, 0, 1, -0.020 * W),
        resample=Image.Resampling.BILINEAR,
    )
    shadow = shadow.filter(ImageFilter.GaussianBlur(radius=0.018 * W))
    shadow_layer = Image.new("RGBA", (W, W), (*SHADOW_COLOR, 0))
    shadow_layer.putalpha(shadow.point(lambda v: round(v * 0.45)))
    canvas.alpha_composite(shadow_layer)

    canvas.paste((*NIB_COLOR, 255), (0, 0), mask)
    return canvas


def main() -> None:
    ASSETS.mkdir(parents=True, exist_ok=True)
    art = render()

    for size, name in ((512, "icon-512.png"), (256, "icon-256.png")):
        art.resize((size, size), Image.Resampling.LANCZOS).save(
            ASSETS / name, format="PNG", optimize=True
        )

    art.resize((256, 256), Image.Resampling.LANCZOS).save(
        ASSETS / "mint-ink-toolbar.ico",
        format="ICO",
        sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)],
        # NSIS y el Explorador de Windows esperan entradas BMP/DIB en el ICO
        # (Pillow usaría PNG comprimido, que solo es válido para 256x256).
        bitmap_format="bmp",
    )

    print(f"Iconos generados en {ASSETS}")


if __name__ == "__main__":
    main()
