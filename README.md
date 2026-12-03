# Mint Ink Toolbar (`inking_tool_linux`)

Aplicación nativa en **C++20** para Linux Mint (**X11 / Xorg** sobre Cinnamon, MATE y Xfce), inspirada en `PowerPoint Inking Toolbar` de Windows, con superposición de anotación en pantalla, pizarra negra/blanca y cronómetro/temporizador de presentación integrado.

## Dependencias de compilación (Linux Mint / Ubuntu)

```bash
sudo apt update && sudo apt install -y \
  cmake ninja-build pkg-config \
  libgtk-3-dev libcairo2-dev \
  libx11-dev libxfixes-dev libxi-dev libxrandr-dev libxrender-dev libxtst-dev \
  libnotify-dev nlohmann-json3-dev libgtest-dev \
  xvfb picom dbus-x11
```

## Compilación y pruebas

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

## Ejecución y lanzador `.desktop`

```bash
./build/mint-ink-toolbar
```

Para instalar el acceso directo en el menú o escritorio:

```bash
chmod +x packaging/mint-ink-toolbar.desktop
cp packaging/mint-ink-toolbar.desktop ~/.local/share/applications/
```
