#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Barra de Herramientas para Presentaciones (v2 - Compatible con AutoKey, X11 y Wayland)
"""

import os
import subprocess
import sys
import time

# ==============================================================================
# 1. SI SE EJECUTA DESDE AUTOKEY SIN ARGUMENTO "--gui", LANZAR PROCESO SEPARADO
# ==============================================================================
if "--gui" not in sys.argv:
    script_path = os.path.abspath(__file__)
    subprocess.Popen(
        [sys.executable, script_path, "--gui"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        start_new_session=True,
    )
    sys.exit(0)

# ==============================================================================
# 2. INTERFAZ GRÁFICA INDEPENDIENTE
# ==============================================================================
import tkinter as tk
from tkinter import colorchooser, messagebox

CONFIG_FILE = os.path.expanduser("~/.config/autokey_inking_toolbar.ini")
IS_WAYLAND = os.environ.get("XDG_SESSION_TYPE", "").lower() == "wayland"


class InkingToolbarApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Inking Toolbar")

        # En X11 usamos ventana sin bordes flotante; en Wayland mantenemos decoración
        # mínima para evitar que el compositor la oculte.
        if not IS_WAYLAND:
            self.root.overrideredirect(True)

        self.root.attributes("-topmost", True)
        self.root.configure(bg="#2b2b2b")

        self.win_x = 120
        self.win_y = 120
        self.orientation = "H"
        self.collapsed = False
        self.current_tool = "pointer"
        self.pen_color = "#ff0000"
        self.prev_x = None
        self.prev_y = None
        self.drag_data = {"x": 0, "y": 0}

        self.load_config()
        if not IS_WAYLAND:
            self.root.geometry(f"+{self.win_x}+{self.win_y}")

        self.overlay = None
        self.canvas = None
        self.build_ui()

        # Forzar visibilidad al iniciar
        self.root.update_idletasks()
        self.root.deiconify()
        self.root.lift()

    def load_config(self):
        if os.path.exists(CONFIG_FILE):
            try:
                with open(CONFIG_FILE, "r") as f:
                    for line in f:
                        if "=" in line:
                            k, v = line.strip().split("=", 1)
                            if k == "x":
                                self.win_x = max(0, int(v))
                            elif k == "y":
                                self.win_y = max(0, int(v))
                            elif k == "orientation":
                                self.orientation = v
                            elif k == "color":
                                self.pen_color = v
            except Exception:
                pass

    def save_config(self):
        os.makedirs(os.path.dirname(CONFIG_FILE), exist_ok=True)
        try:
            with open(CONFIG_FILE, "w") as f:
                f.write(f"x={self.root.winfo_x()}\n")
                f.write(f"y={self.root.winfo_y()}\n")
                f.write(f"orientation={self.orientation}\n")
                f.write(f"color={self.pen_color}\n")
        except Exception:
            pass

    def build_ui(self):
        for widget in self.root.winfo_children():
            widget.destroy()

        side = tk.LEFT if self.orientation == "H" else tk.TOP
        pad = (2, 2)

        grip = tk.Label(
            self.root, text="⠿", bg="#1f1f1f", fg="#aaaaaa",
            cursor="fleur", padx=6, pady=4, font=("Sans", 12, "bold")
        )
        grip.pack(side=side, fill=tk.BOTH, padx=pad, pady=pad)
        grip.bind("<ButtonPress-1>", self.start_move)
        grip.bind("<ButtonRelease-1>", self.stop_move)
        grip.bind("<B1-Motion>", self.do_move)
        grip.bind("<Double-Button-1>", self.toggle_collapse)

        if self.collapsed:
            return

        buttons = [
            ("↖", "Puntero (Esc)", self.activate_pointer, "#3c3f41"),
            ("✎", "Bolígrafo", self.activate_pen, "#3c3f41"),
            ("🖍", "Resaltador", self.activate_highlighter, "#3c3f41"),
            ("⌫", "Borrar trazos", self.clear_drawings, "#3c3f41"),
            ("🎨", "Color", self.choose_color, self.pen_color),
            ("◀", "Anterior (PgUp)", lambda: self.send_key("Prior"), "#3c3f41"),
            ("▶", "Siguiente (PgDn)", lambda: self.send_key("Next"), "#3c3f41"),
            ("⬛", "Pantalla negra (B)", lambda: self.send_key("b"), "#3c3f41"),
            ("⬜", "Pantalla blanca (W)", lambda: self.send_key("w"), "#3c3f41"),
            ("↻", "Rotar barra", self.toggle_orientation, "#3c3f41"),
            ("✕", "Cerrar", self.quit_app, "#7a2b2b"),
        ]

        for symbol, tooltip_text, cmd, bg_color in buttons:
            fg_color = "#ffffff" if bg_color != "#ffffff" else "#000000"
            btn = tk.Button(
                self.root, text=symbol, command=cmd,
                bg=bg_color, fg=fg_color, activebackground="#555555",
                relief=tk.FLAT, padx=7, pady=4, font=("Sans", 11)
            )
            btn.pack(side=side, padx=pad, pady=pad)
            self.create_tooltip(btn, tooltip_text)

    def create_tooltip(self, widget, text):
        tip = None
        def enter(event):
            nonlocal tip
            x = widget.winfo_rootx() + 15
            y = widget.winfo_rooty() + 30
            tip = tk.Toplevel(widget)
            tip.wm_overrideredirect(True)
            tip.attributes("-topmost", True)
            tip.wm_geometry(f"+{x}+{y}")
            lbl = tk.Label(
                tip, text=text, bg="#ffffe0", fg="#000000",
                relief=tk.SOLID, borderwidth=1, font=("Sans", 9), padx=4, pady=2
            )
            lbl.pack()
        def leave(event):
            nonlocal tip
            if tip:
                tip.destroy()
                tip = None
        widget.bind("<Enter>", enter)
        widget.bind("<Leave>", leave)

    def start_move(self, event):
        self.drag_data["x"] = event.x
        self.drag_data["y"] = event.y

    def stop_move(self, event):
        self.save_config()

    def do_move(self, event):
        if IS_WAYLAND:
            return
        x = self.root.winfo_x() + (event.x - self.drag_data["x"])
        y = self.root.winfo_y() + (event.y - self.drag_data["y"])
        self.root.geometry(f"+{x}+{y}")

    def toggle_collapse(self, event=None):
        self.collapsed = not self.collapsed
        self.build_ui()

    def toggle_orientation(self):
        self.orientation = "V" if self.orientation == "H" else "H"
        self.save_config()
        self.build_ui()

    def send_key(self, key_name):
        self.root.withdraw()
        time.sleep(0.1)
        try:
            subprocess.run(["xdotool", "key", key_name], check=False)
        except FileNotFoundError:
            messagebox.showerror(
                "Falta xdotool",
                "Instala xdotool ejecutando:\nsudo apt install xdotool"
            )
        finally:
            self.root.deiconify()
            self.root.lift()

    def ensure_overlay(self):
        if self.overlay is None or not tk.Toplevel.winfo_exists(self.overlay):
            self.overlay = tk.Toplevel(self.root)
            self.overlay.attributes("-fullscreen", True)
            self.overlay.attributes("-topmost", True)
            self.overlay.wait_visibility(self.overlay)
            self.overlay.attributes("-alpha", 0.35)

            self.canvas = tk.Canvas(
                self.overlay, bg="#111111", highlightthickness=0, cursor="pencil"
            )
            self.canvas.pack(fill=tk.BOTH, expand=True)
            self.canvas.bind("<ButtonPress-1>", self.on_draw_start)
            self.canvas.bind("<B1-Motion>", self.on_draw_move)
            self.canvas.bind("<ButtonRelease-1>", self.on_draw_end)
            self.overlay.bind("<Escape>", lambda e: self.activate_pointer())
            self.root.lift()

    def activate_pointer(self):
        self.current_tool = "pointer"
        if self.overlay is not None and tk.Toplevel.winfo_exists(self.overlay):
            self.overlay.destroy()
            self.overlay = None

    def activate_pen(self):
        self.current_tool = "pen"
        self.ensure_overlay()
        self.canvas.config(cursor="pencil")
        self.root.lift()

    def activate_highlighter(self):
        self.current_tool = "highlighter"
        self.ensure_overlay()
        self.canvas.config(cursor="dotbox")
        self.root.lift()

    def clear_drawings(self):
        if self.canvas is not None and tk.Toplevel.winfo_exists(self.canvas):
            self.canvas.delete("all")

    def choose_color(self):
        color = colorchooser.askcolor(initialcolor=self.pen_color, title="Selecciona color")
        if color and color[1]:
            self.pen_color = color[1]
            self.save_config()
            self.build_ui()
            if self.overlay:
                self.root.lift()

    def on_draw_start(self, event):
        self.prev_x = event.x
        self.prev_y = event.y

    def on_draw_move(self, event):
        if self.prev_x is not None and self.prev_y is not None:
            width = 4 if self.current_tool == "pen" else 18
            color = self.pen_color if self.current_tool == "pen" else "#ffff00"
            self.canvas.create_line(
                self.prev_x, self.prev_y, event.x, event.y,
                fill=color, width=width, capstyle=tk.ROUND, smooth=True
            )
        self.prev_x = event.x
        self.prev_y = event.y

    def on_draw_end(self, event):
        self.prev_x = None
        self.prev_y = None

    def quit_app(self):
        self.save_config()
        self.root.destroy()


def main():
    root = tk.Tk()
    InkingToolbarApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()
