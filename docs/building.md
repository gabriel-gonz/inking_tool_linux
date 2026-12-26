# Compilación e instalación

## Requisitos generales

- CMake 3.20 o superior.
- Compilador C++20.
- `nlohmann-json`.
- GoogleTest para compilar las pruebas.
- Ninja es opcional.

## Linux Mint / Ubuntu (X11)

Instalar dependencias:

```bash
sudo apt update
sudo apt install -y \
  cmake ninja-build pkg-config \
  libgtk-3-dev libcairo2-dev \
  libx11-dev libxfixes-dev libxi-dev libxrandr-dev libxrender-dev libxtst-dev \
  libnotify-dev libglib2.0-dev nlohmann-json3-dev libgtest-dev \
  xvfb picom dbus-x11 xclip
```

Configurar y compilar:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Ejecutable: `build/mint-ink-toolbar`.

La aplicación requiere una sesión X11/Xorg. Wayland nativo no está soportado por el backend X11; iniciar una sesión Cinnamon/MATE/Xfce sobre Xorg o utilizar aplicaciones XWayland cuando corresponda.

## Windows (MSYS2 UCRT64)

Usar la terminal **MSYS2 UCRT64** y mantener CMake, compilador, pkg-config y DLL del mismo entorno.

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
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
```

Ejecutable: `build-win/mint-ink-toolbar.exe`.

## Ejecutar

```bash
./build/mint-ink-toolbar
# Windows
./build-win/mint-ink-toolbar.exe
```

En Windows se puede ejecutar desde MSYS2 UCRT64 o agregar `C:\\msys64\\ucrt64\\bin` al `PATH`. Para distribución, el script `packaging/windows/bundle-runtime.sh` prepara las DLL/runtime GTK requeridas.

## Empaquetado

Linux:

```bash
packaging/linux/build-deb.sh
```

Windows:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-nsis zip
packaging/windows/build-installer.sh
```

Los scripts permiten `BUILD_DIR`, `OUT_DIR` y `SKIP_BUILD=1`. El instalador Windows lee la versión de `CMakeLists.txt` y genera instalador NSIS y ZIP portable.

## Configuración y recursos

- La configuración del usuario se guarda en el directorio de configuración de la plataforma.
- `ui.export_directory` permite personalizar el directorio de exportación de capturas; vacío significa usar el directorio de imágenes del sistema.
- Los iconos de la barra se generan con `python3 packaging/icon/generate-toolbar-icons.py` (Pillow).
- Los directorios de compilación no forman parte del código fuente.

## Nota de versión para esta rama

La rama Git se denomina `release/v1.3.0`, pero el archivo inspeccionado `CMakeLists.txt` declara `project(... VERSION 1.2.0)`. Los nombres de paquetes del README también muestran 1.2.0. Esta discrepancia se registra como hallazgo; esta documentación no cambia metadatos funcionales de versión.
