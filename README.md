# Mint Ink Toolbar (`inking_tool_linux`)

Aplicación nativa en **C++20** inspirada en `PowerPoint Inking Toolbar` de Windows, con superposición de anotación en pantalla, pizarra negra/blanca y cronómetro/temporizador de presentación integrado.

Plataformas soportadas:

- **Linux Mint / Ubuntu** sobre **X11 / Xorg** (Cinnamon, MATE y Xfce).
- **Windows 10/11** mediante el backend nativo **Win32**.

## Requisitos comunes

- CMake **3.20** o superior.
- Compilador con soporte **C++20**.
- `nlohmann-json` y `GTest` (para las pruebas unitarias).
- `Ninja` es opcional pero recomendado.

## Dependencias en Linux Mint / Ubuntu

```bash
sudo apt update && sudo apt install -y \
  cmake ninja-build pkg-config \
  libgtk-3-dev libcairo2-dev \
  libx11-dev libxfixes-dev libxi-dev libxrandr-dev libxrender-dev libxtst-dev \
  libnotify-dev nlohmann-json3-dev libgtest-dev \
  xvfb picom dbus-x11 xclip
```

## Compilar en Linux

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

El ejecutable queda en `./build/mint-ink-toolbar`.

> La aplicación requiere una sesión **X11/Xorg**. En Wayland (incluido el de Linux Mint) inicia sesión con “Cinnamon (Xorg)” o equivalente.

## Dependencias en Windows (MSYS2 UCRT64)

Se recomienda [MSYS2](https://www.msys2.org/) con el entorno **UCRT64**. Abre la terminal **“MSYS2 UCRT64”** y actualiza/instala los paquetes:

```bash
pacman -Syu
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-gtk3 \
  mingw-w64-ucrt-x86_64-nlohmann-json \
  mingw-w64-ucrt-x86_64-gtest
```

> Usa siempre la terminal **MSYS2 UCRT64** (no MSYS, MINGW32 ni CLANG64), para que `cmake`, `pkg-config` y las DLL de GTK3 correspondan al mismo entorno.

## Compilar en Windows

Desde la terminal **MSYS2 UCRT64**, en la raíz del proyecto:

```bash
cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
```

El ejecutable queda en `./build-win/mint-ink-toolbar.exe`. En `Release` se genera sin ventana de consola; en `Debug` la consola permanece visible para ver los mensajes de diagnóstico.

### Ejecutar en Windows

- Ejecuta el binario desde la propia terminal **MSYS2 UCRT64**, o
- agrega `C:\msys64\ucrt64\bin` al `PATH`.

Fuera de ese entorno, GTK3/Cairo no encuentran sus DLL. Para distribuir el `.exe`, copia junto a él las DLL necesarias (puedes listarlas con `ldd mint-ink-toolbar.exe`).

## Pruebas

Pruebas unitarias (multiplataforma; ejecutar en cada sistema):

```bash
ctest --test-dir build --output-on-failure        # Linux
ctest --test-dir build-win --output-on-failure    # Windows
```

Prueba de integración headless (solo Linux, requiere Xvfb):

```bash
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

## Capturas de pantalla

El botón 📷 (o el método `ExportSnapshot`) guarda un PNG con las anotaciones en la carpeta de imágenes del sistema y, además, lo copia al portapapeles:

- **Linux**: `~/Imágenes/Mint Ink Toolbar/` según `XDG_PICTURES_DIR` (puede ser `~/Pictures` en un sistema en inglés).
- **Windows**: `C:\Users\<usuario>\Imágenes\Mint Ink Toolbar\` (la carpeta localizada que reporta el sistema, también si está redirigida a OneDrive).

Los nombres de carpeta localizados (`Imágenes`, `Pictures`, etc.) se resuelven con las APIs del sistema, nunca con rutas fijas. El nombre del archivo es `annotation_YYYYMMDD_HHMMSS.png`.

La opción `ui.export_directory` de `config.json` permite fijar otra carpeta; si queda vacía (valor por defecto), se usa la carpeta de imágenes del sistema. En Linux el portapapeles lo mantiene la aplicación mientras está en ejecución; si la cierras, el contenido puede perderse salvo que haya un gestor de portapapeles.

## Ejecución

```bash
./build/mint-ink-toolbar          # Linux
./build-win/mint-ink-toolbar.exe  # Windows
```

## Lanzador `.desktop` (solo Linux)

Para instalar el acceso directo en el menú de aplicaciones:

```bash
chmod +x packaging/mint-ink-toolbar.desktop
cp packaging/mint-ink-toolbar.desktop ~/.local/share/applications/
```

El lanzador usa `Exec=mint-ink-toolbar`, por lo que el binario debe estar en el `PATH` (por ejemplo, copiado a `~/.local/bin` o `/usr/local/bin`). Si prefieres ejecutarlo desde otra ruta, ajusta la línea `Exec=` del archivo `.desktop` a la ruta absoluta del binario.

## Estructura del proyecto

```
src/core/        Lógica multiplataforma (estado, configuración, temporizador, borrador)
src/graphics/    Renderizado con Cairo (X11 y DIB de Win32)
src/platform/    Backends de plataforma: x11/ y win32/
src/ipc/         Control por D-Bus (Linux) y Win32 IPC (Windows)
src/ui/          Barra flotante, ventanas emergentes y visualización del temporizador
tests/           Pruebas unitarias y de integración
packaging/       Lanzador .desktop
```

Los directorios de compilación (`build/`, `build-linux/`, `build-win/`) y los respaldos `*.bak` están excluidos por `.gitignore`.
