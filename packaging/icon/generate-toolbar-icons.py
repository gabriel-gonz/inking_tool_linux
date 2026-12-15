#!/usr/bin/env python3
"""Genera los iconos planos de la barra flotante.

Cada icono se dibuja en una rejilla de 24x24, se rasteriza a 512 px y se reduce
a 64 px, de modo que quede nítido a los 28 px que usa la barra. Hay tres
tratamientos visuales:

    solid  Silueta clara rellena + detalles de color (por defecto).
    line   Contorno claro de 2 px + detalles de color.
    color  Cuerpo con color semántico, contorno claro y detalles blancos.

La silueta principal siempre es clara para que el icono siga leyéndose sobre el
fondo normal (#31363b), el hover (#42484f) y el azul de herramienta activa
(#2563eb).

Uso (desde la raíz del repositorio):

    # genera solo la propuesta sólida en assets/icons (lo que carga la app)
    python3 packaging/icon/generate-toolbar-icons.py

    # genera las tres propuestas para compararlas
    python3 packaging/icon/generate-toolbar-icons.py --style all \\
        --out /tmp/opencode/propuestas --preview /tmp/opencode/propuestas

Requiere Pillow (`python3-pil` en Linux Mint/Ubuntu, `python -m pip install Pillow`).
"""

from __future__ import annotations

import argparse
import math
import pathlib

from PIL import Image, ImageDraw

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
DEFAULT_OUT = REPO_ROOT / "assets" / "icons"

GRID = 24.0
RENDER_SIZE = 512
TARGET_SIZE = 64
LINE_WIDTH = 1.9
HALO = 0.8

WHITE = (245, 247, 250, 255)
TRANSPARENT = (0, 0, 0, 0)

RED = (251, 113, 133, 255)
BLUE = (125, 211, 252, 255)
YELLOW = (253, 224, 71, 255)
PINK = (253, 164, 175, 255)
AMBER = (245, 158, 11, 255)
INDIGO = (147, 197, 253, 255)
ORANGE = (253, 186, 116, 255)
SLATE = (203, 213, 225, 255)
CYAN = (103, 232, 249, 255)
GREEN = (110, 231, 183, 255)
CLOSE_RED = (252, 165, 165, 255)

DOT_RED = (239, 68, 68, 255)
DOT_YELLOW = (250, 204, 21, 255)
DOT_GREEN = (34, 197, 94, 255)
DOT_BLUE = (59, 130, 246, 255)

BG_NORMAL = (49, 54, 59, 255)
BG_HOVER = (66, 72, 79, 255)
BG_ACTIVE = (37, 99, 235, 255)

ACCENTS = {
    "normal-pointer.png": WHITE,
    "laser.png": RED,
    "icon-pencil.png": BLUE,
    "highlighter.png": YELLOW,
    "eraser.png": PINK,
    "palette.png": AMBER,
    "icon-undo.png": INDIGO,
    "icon-redo.png": INDIGO,
    "icon-clean-canvas.png": ORANGE,
    "icon-back-slide.png": SLATE,
    "icon-next-slide.png": SLATE,
    "icon-new-page.png": GREEN,
    "icon-presentation.png": GREEN,
    "icon-capture.png": CYAN,
    "icon-play-timer.png": GREEN,
    "icon-reset-timer.png": GREEN,
    "icon-timer.png": GREEN,
    "icon-rotate.png": SLATE,
    "icon-close.png": CLOSE_RED,
}

ROTATIONS = {"eraser.png": 34}


class Pen:
    """Dibuja primitivas resolviendo color y relleno según el estilo."""

    def __init__(self, style: str, accent: tuple[int, int, int, int]) -> None:
        self.style = style
        self.accent = accent
        self.scale = RENDER_SIZE / GRID

    def _resolve(self, role: str, fixed) -> tuple[int, int, int, int]:
        if role == "fixed":
            return fixed
        if self.style == "color":
            return self.accent if role == "base" else WHITE
        return WHITE if role == "base" else self.accent

    def _xy(self, points):
        return [(x * self.scale, y * self.scale) for x, y in points]

    def _stroke(self, draw, points, width: float, color) -> None:
        w = max(1, int(round(width)))
        draw.line(points, fill=color, width=w, joint="curve")
        r = w / 2.0
        for x, y in (points[0], points[-1]):
            draw.ellipse((x - r, y - r, x + r, y + r), fill=color)

    def _arc(self, draw, cx, cy, radius, start, end, width, color) -> None:
        w = max(1, int(round(width)))
        box = (cx - radius, cy - radius, cx + radius, cy + radius)
        draw.arc(box, start=start, end=end, fill=color, width=w)
        r = w / 2.0
        for angle in (start, end):
            rad = math.radians(angle)
            x = cx + radius * math.cos(rad)
            y = cy + radius * math.sin(rad)
            draw.ellipse((x - r, y - r, x + r, y + r), fill=color)

    def _halo_poly(self, draw, pts) -> None:
        draw.polygon(pts, fill=WHITE)
        self._stroke(draw, pts + [pts[0]], 2 * HALO * self.scale, WHITE)

    def poly(
        self, draw, points, role="base", cut=False, filled=False, fixed=None
    ) -> None:
        pts = self._xy(points)
        color = self._resolve(role, fixed)
        closed = pts + [pts[0]]
        if cut:
            if self.style == "line":
                return
            if self.style == "color":
                self._halo_poly(draw, pts)
            draw.polygon(pts, fill=TRANSPARENT)
            return
        if self.style == "line" and role == "base" and not filled:
            self._stroke(draw, closed, LINE_WIDTH * self.scale, color)
            return
        if self.style == "color" and role != "fixed":
            self._halo_poly(draw, pts)
        draw.polygon(pts, fill=color)
        if role != "fixed":
            self._stroke(draw, closed, 0.6 * self.scale, color)

    def circle(
        self, draw, cx, cy, radius, role="base", cut=False, rim=True, fixed=None
    ) -> None:
        center = (cx * self.scale, cy * self.scale)
        r = radius * self.scale
        box = (center[0] - r, center[1] - r, center[0] + r, center[1] + r)
        color = self._resolve(role, fixed)
        if cut:
            if self.style == "line":
                if rim:
                    self._ring(draw, center, r, LINE_WIDTH * self.scale, WHITE)
                return
            if self.style == "color" and rim:
                big = r + HALO * self.scale
                draw.ellipse(
                    (center[0] - big, center[1] - big, center[0] + big, center[1] + big),
                    fill=WHITE,
                )
            draw.ellipse(box, fill=TRANSPARENT)
            return
        if self.style == "line" and role == "base":
            self._ring(draw, center, r, LINE_WIDTH * self.scale, color)
            return
        if self.style == "color" and role != "fixed":
            big = r + HALO * self.scale
            draw.ellipse(
                (center[0] - big, center[1] - big, center[0] + big, center[1] + big),
                fill=WHITE,
            )
        draw.ellipse(box, fill=color)

    def _ring(self, draw, center, radius, width, color) -> None:
        w = max(1, int(round(width)))
        box = (center[0] - radius, center[1] - radius, center[0] + radius, center[1] + radius)
        draw.ellipse(box, outline=color, width=w)

    def ring(self, draw, cx, cy, radius, width=2.0, role="base", fixed=None) -> None:
        center = (cx * self.scale, cy * self.scale)
        r = radius * self.scale
        color = self._resolve(role, fixed)
        if self.style == "color" and role != "fixed":
            self._ring(draw, center, r, width * self.scale + 2 * HALO * self.scale, WHITE)
        self._ring(draw, center, r, width * self.scale, color)

    def line(self, draw, points, width=2.0, role="base", fixed=None) -> None:
        pts = self._xy(points)
        color = self._resolve(role, fixed)
        if self.style == "color" and role != "fixed":
            self._stroke(draw, pts, width * self.scale + 2 * HALO * self.scale, WHITE)
        self._stroke(draw, pts, width * self.scale, color)

    def arc(self, draw, cx, cy, radius, start, end, width=2.0, role="base", fixed=None) -> None:
        center = (cx * self.scale, cy * self.scale)
        r = radius * self.scale
        color = self._resolve(role, fixed)
        if self.style == "color" and role != "fixed":
            self._arc(
                draw,
                center[0],
                center[1],
                r,
                start,
                end,
                width * self.scale + 2 * HALO * self.scale,
                WHITE,
            )
        self._arc(draw, center[0], center[1], r, start, end, width * self.scale, color)

    def rrect(self, draw, box, radius=1.5, role="base", cut=False, fixed=None) -> None:
        x0, y0, x1, y1 = (v * self.scale for v in box)
        rad = radius * self.scale
        color = self._resolve(role, fixed)
        if cut:
            if self.style == "line":
                return
            if self.style == "color":
                h = HALO * self.scale
                draw.rounded_rectangle(
                    (x0 - h, y0 - h, x1 + h, y1 + h), radius=rad + h, fill=WHITE
                )
            draw.rounded_rectangle((x0, y0, x1, y1), radius=rad, fill=TRANSPARENT)
            return
        if self.style == "line" and role == "base":
            draw.rounded_rectangle(
                (x0, y0, x1, y1),
                radius=rad,
                outline=color,
                width=max(1, int(round(LINE_WIDTH * self.scale))),
            )
            return
        if self.style == "color" and role != "fixed":
            h = HALO * self.scale
            draw.rounded_rectangle(
                (x0 - h, y0 - h, x1 + h, y1 + h), radius=rad + h, fill=WHITE
            )
        draw.rounded_rectangle((x0, y0, x1, y1), radius=rad, fill=color)


# --- Iconos -----------------------------------------------------------------


def normal_pointer(p: Pen, d) -> None:
    p.poly(
        d,
        [(6.2, 2.2), (6.2, 18.4), (10.1, 14.4), (12.7, 20.8), (15.7, 19.5), (13.1, 13.2), (18.6, 12.6)],
    )


def laser(p: Pen, d) -> None:
    p.poly(
        d,
        [(4.8, 3.2), (4.8, 17.4), (8.4, 14.1), (10.4, 19.6), (13.0, 18.5), (11.0, 13.0), (15.4, 12.4)],
    )
    p.line(d, [(12.6, 9.4), (19.2, 3.6)], width=1.5, role="accent")
    p.circle(d, 20.4, 2.9, 1.3, role="accent")


def pencil(p: Pen, d) -> None:
    p.poly(d, [(17.4, 2.4), (21.6, 6.6), (9.0, 19.2), (4.4, 19.2), (4.4, 14.6)])
    p.poly(d, [(4.4, 19.2), (4.4, 14.6), (9.0, 19.2)], role="accent")


def highlighter(p: Pen, d) -> None:
    p.rrect(d, (8.0, 3.2, 16.0, 13.4), radius=1.4)
    p.poly(d, [(7.2, 13.4), (16.8, 13.4), (15.2, 20.4), (8.8, 20.4)], role="accent")


def eraser(p: Pen, d) -> None:
    p.rrect(d, (7.0, 3.4, 17.0, 20.6), radius=2.3)
    p.rrect(d, (7.0, 13.0, 17.0, 20.6), radius=2.3, role="accent")


def palette(p: Pen, d) -> None:
    p.circle(d, 12.0, 12.1, 9.3)
    p.circle(d, 8.9, 14.9, 2.7, cut=True)
    for (x, y), color in (
        ((8.3, 8.0), DOT_RED),
        ((12.6, 6.1), DOT_YELLOW),
        ((16.8, 8.0), DOT_GREEN),
        ((16.2, 12.2), DOT_BLUE),
    ):
        p.circle(d, x, y, 1.45, role="fixed", fixed=color)


def undo(p: Pen, d) -> None:
    p.line(d, [(9.2, 9.4), (13.4, 9.4)], width=2.0)
    p.arc(d, 13.4, 14.9, 5.5, 270, 90, width=2.0)
    p.line(d, [(13.4, 20.4), (10.2, 20.4)], width=2.0)
    p.poly(d, [(4.2, 9.4), (9.0, 6.4), (9.0, 12.4)])


def redo(p: Pen, d) -> None:
    p.line(d, [(14.8, 9.4), (10.6, 9.4)], width=2.0)
    p.arc(d, 10.6, 14.9, 5.5, 90, 270, width=2.0)
    p.line(d, [(10.6, 20.4), (13.8, 20.4)], width=2.0)
    p.poly(d, [(19.8, 9.4), (15.0, 6.4), (15.0, 12.4)])


def clean_canvas(p: Pen, d) -> None:
    p.rrect(d, (9.4, 2.4, 14.6, 5.0), radius=1.0)
    p.rrect(d, (5.0, 5.0, 19.0, 7.6), radius=1.1)
    p.poly(d, [(6.6, 8.4), (17.4, 8.4), (16.4, 21.2), (7.6, 21.2)])
    p.line(d, [(10.5, 11.2), (10.5, 18.4)], width=1.1, role="accent")
    p.line(d, [(13.5, 11.2), (13.5, 18.4)], width=1.1, role="accent")


def back_slide(p: Pen, d) -> None:
    p.rrect(d, (4.0, 6.0, 6.2, 18.0), radius=1.1)
    p.poly(d, [(19.0, 6.0), (19.0, 18.0), (9.4, 12.0)])


def next_slide(p: Pen, d) -> None:
    p.rrect(d, (17.8, 6.0, 20.0, 18.0), radius=1.1)
    p.poly(d, [(5.0, 6.0), (5.0, 18.0), (14.6, 12.0)])


def new_page(p: Pen, d) -> None:
    # Hoja con esquina doblada y un signo + centrado.
    p.poly(d, [(5.6, 2.4), (14.8, 2.4), (18.4, 6.0), (18.4, 21.6), (5.6, 21.6)])
    p.poly(d, [(14.8, 2.4), (18.4, 6.0), (14.8, 6.0)], role="accent")
    p.line(d, [(8.6, 12.0), (15.4, 12.0)], width=1.7, role="accent")
    p.line(d, [(12.0, 8.6), (12.0, 15.4)], width=1.7, role="accent")


def presentation(p: Pen, d) -> None:
    # Pantalla de proyección con triángulo de reproducción y soporte.
    p.rrect(d, (3.0, 3.2, 21.0, 17.2), radius=1.7)
    p.poly(d, [(9.6, 6.8), (16.0, 10.2), (9.6, 13.6)], role="accent")
    p.line(d, [(12.0, 17.2), (12.0, 20.4)], width=1.8)
    p.line(d, [(8.2, 20.8), (15.8, 20.8)], width=1.8)


def capture(p: Pen, d) -> None:
    p.rrect(d, (3.2, 7.2, 20.8, 20.0), radius=2.6)
    if p.style == "line":
        # Sin el borde inferior del visor, que quedaría visible dentro del cuerpo.
        p.line(
            d,
            [(8.2, 8.4), (8.2, 4.0), (15.8, 4.0), (15.8, 8.4)],
            width=LINE_WIDTH,
        )
    else:
        p.rrect(d, (8.2, 4.0, 15.8, 8.4), radius=1.4)
    p.ring(d, 12.0, 13.6, 3.9, width=1.8, role="accent")
    p.circle(d, 18.0, 10.2, 1.0, role="fixed", fixed=DOT_YELLOW)


def play_timer(p: Pen, d) -> None:
    p.rrect(d, (10.2, 1.8, 13.8, 3.8), radius=0.8)
    p.ring(d, 12.0, 12.6, 8.0, width=2.2)
    p.poly(d, [(10.2, 8.8), (16.2, 12.6), (10.2, 16.4)], role="accent")


def reset_timer(p: Pen, d) -> None:
    # Reloj con una flecha circular por encima, separada del aro interior.
    p.ring(d, 11.6, 13.2, 5.8, width=2.0)
    p.line(d, [(11.6, 13.2), (11.6, 9.4)], width=1.6)
    p.line(d, [(11.6, 13.2), (14.4, 14.6)], width=1.6)
    p.arc(d, 11.6, 13.2, 9.2, 200, 340, width=1.8, role="accent")
    p.poly(
        d,
        [(19.7, 8.5), (21.6, 9.6), (18.9, 10.5)],
        role="accent",
        filled=True,
    )


def timer(p: Pen, d) -> None:
    p.rrect(d, (10.2, 2.0, 13.8, 4.0), radius=0.8)
    p.ring(d, 12.0, 12.8, 7.6, width=2.2)
    p.line(d, [(12.0, 12.8), (12.0, 8.0)], width=1.9, role="accent")
    p.line(d, [(12.0, 12.8), (15.4, 14.6)], width=1.9, role="accent")


def rotate(p: Pen, d) -> None:
    p.arc(d, 12.0, 12.0, 7.6, 290, 200, width=2.1)
    p.poly(d, [(13.4, 2.6), (18.2, 4.6), (14.6, 8.2)])


def close(p: Pen, d) -> None:
    p.line(d, [(6.2, 6.2), (17.8, 17.8)], width=2.6, role="fixed", fixed=CLOSE_RED)
    p.line(d, [(17.8, 6.2), (6.2, 17.8)], width=2.6, role="fixed", fixed=CLOSE_RED)


ICONS = {
    "normal-pointer.png": normal_pointer,
    "laser.png": laser,
    "icon-pencil.png": pencil,
    "highlighter.png": highlighter,
    "eraser.png": eraser,
    "palette.png": palette,
    "icon-undo.png": undo,
    "icon-redo.png": redo,
    "icon-clean-canvas.png": clean_canvas,
    "icon-back-slide.png": back_slide,
    "icon-next-slide.png": next_slide,
    "icon-new-page.png": new_page,
    "icon-presentation.png": presentation,
    "icon-capture.png": capture,
    "icon-play-timer.png": play_timer,
    "icon-reset-timer.png": reset_timer,
    "icon-timer.png": timer,
    "icon-rotate.png": rotate,
    "icon-close.png": close,
}


def render_icon(name: str, style: str) -> Image.Image:
    image = Image.new("RGBA", (RENDER_SIZE, RENDER_SIZE), TRANSPARENT)
    draw = ImageDraw.Draw(image)
    ICONS[name](Pen(style, ACCENTS[name]), draw)
    if name in ROTATIONS:
        image = image.rotate(
            ROTATIONS[name], resample=Image.Resampling.BICUBIC, expand=False
        )
    return image.resize((TARGET_SIZE, TARGET_SIZE), Image.Resampling.LANCZOS)


# --- Hojas de contactos -----------------------------------------------------


def make_background_sheet(icons, path: pathlib.Path) -> None:
    cell, gap, label_w, pad = 40, 4, 62, 10
    width = label_w + len(icons) * (cell + gap) + pad
    height = pad + 3 * (cell + gap) + pad
    sheet = Image.new("RGBA", (width, height), (24, 26, 28, 255))
    draw = ImageDraw.Draw(sheet)
    for row, (label, bg) in enumerate(
        (("normal", BG_NORMAL), ("hover", BG_HOVER), ("activo", BG_ACTIVE))
    ):
        y = pad + row * (cell + gap)
        draw.text((6, y + cell // 2 - 5), label, fill=(220, 224, 228, 255))
        for col, (_, icon) in enumerate(icons.items()):
            x = label_w + col * (cell + gap)
            draw.rounded_rectangle(
                (x, y, x + cell - 1, y + cell - 1), radius=6, fill=bg
            )
            thumb = icon.resize((28, 28), Image.Resampling.LANCZOS)
            sheet.alpha_composite(thumb, (x + (cell - 28) // 2, y + (cell - 28) // 2))
    sheet.save(path)


def make_zoom_sheet(icons, path: pathlib.Path) -> None:
    cell, gap, pad, columns = 138, 10, 14, 9
    rows = (len(icons) + columns - 1) // columns
    width = pad + columns * (cell + gap)
    height = pad + rows * (cell + gap)
    sheet = Image.new("RGBA", (width, height), (24, 26, 28, 255))
    draw = ImageDraw.Draw(sheet)
    for index, icon in enumerate(icons.values()):
        row, col = divmod(index, columns)
        x = pad + col * (cell + gap)
        y = pad + row * (cell + gap)
        draw.rounded_rectangle((x, y, x + cell, y + cell), radius=12, fill=BG_NORMAL)
        big = icon.resize((128, 128), Image.Resampling.LANCZOS)
        sheet.alpha_composite(big, (x + (cell - 128) // 2, y + (cell - 128) // 2))
    sheet.save(path)


# --- CLI --------------------------------------------------------------------


def generate_style(style: str, out_dir: pathlib.Path) -> dict[str, Image.Image]:
    out_dir.mkdir(parents=True, exist_ok=True)
    icons: dict[str, Image.Image] = {}
    total = 0
    for name in ICONS:
        icon = render_icon(name, style)
        icons[name] = icon
        destination = out_dir / name
        icon.save(destination, format="PNG", optimize=True, compress_level=9)
        total += destination.stat().st_size
    print(f"  {style}: {len(icons)} iconos, {total / 1024:.1f} KB en {out_dir}")
    return icons


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--style",
        choices=("solid", "line", "color", "all"),
        default="solid",
        help="tratamiento visual a generar (por defecto: solid)",
    )
    parser.add_argument(
        "--out",
        type=pathlib.Path,
        default=DEFAULT_OUT,
        help=f"carpeta de salida (por defecto: {DEFAULT_OUT})",
    )
    parser.add_argument(
        "--preview",
        type=pathlib.Path,
        default=None,
        help="si se indica, genera hojas de contactos en esta carpeta",
    )
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    styles = ("solid", "line", "color") if args.style == "all" else (args.style,)

    for style in styles:
        if args.style == "all":
            out_dir = args.out / style / "icons"
        else:
            out_dir = args.out
        icons = generate_style(style, out_dir)

        if args.preview:
            args.preview.mkdir(parents=True, exist_ok=True)
            background = args.preview / f"iconos-{style}-fondo.png"
            zoom = args.preview / f"iconos-{style}-zoom.png"
            make_background_sheet(icons, background)
            make_zoom_sheet(icons, zoom)
            print(f"  hojas: {background} y {zoom}")


if __name__ == "__main__":
    main()
