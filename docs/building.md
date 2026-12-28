# Compilación, instalación y empaquetado

## Requisitos

- CMake 3.20+.
- Compilador C++20.
- nlohmann-json y Threads.
- GTK3 y Cairo.
- GoogleTest para construir las pruebas.

## Linux Mint / Ubuntu X11

```bash
sudo apt update
sudo apt install -y \
  cmake ninja-build pkg-config g++ \
  libgtk-3-dev libcairo2-dev \
  libx11-dev libxfixes-dev libxi-dev libxrandr-dev libxrender-dev libxtst-dev \
  libnotify-dev libglib2.0-dev nlohmann-json3-dev libgtest-dev \
  xvfb xauth dbus-x11 picom xclip
```

Configurar/compilar:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Ejecutable: `build/mint-ink-toolbar`.

La aplicación detecta Wayland y no continúa; se requiere sesión X11/Xorg.

## Windows (MSYS2 UCRT64)

Abrir terminal MSYS2 UCRT64:

```bash
pacman -Syu
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-gtk3 \
  mingw-w64-ucrt-x86_64-cairo \
  mingw-w64-ucrt-x86_64-nlohmann-json \
  mingw-w64-ucrt-x86_64-gtest
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-win
ctest --test-dir build-win --output-on-failure
```

Ejecutable: `build-win/mint-ink-toolbar.exe`. Ejecutar desde UCRT64 o agregar `C:\\msys64\\ucrt64\\bin` al PATH.

## Prueba de integración Linux

```bash
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

Requiere Xvfb, xauth, D-Bus, picom, xclip y utilidades de sistema.

## Empaquetado DEB

```bash
packaging/linux/build-deb.sh
```

Variables opcionales: `BUILD_DIR`, `OUT_DIR`, `SKIP_BUILD=1`. CMake/CPack toma la versión del proyecto. El paquete incluye plugin ONLYOFFICE y script de integración DeckCraft.

## Empaquetado Windows

En UCRT64 instalar NSIS y zip:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-nsis zip
packaging/windows/build-installer.sh
```

Genera instalador NSIS y ZIP portable en `build-win/packages/`. El script llama a `bundle-runtime.sh`, copia DLL recursivas con ldd, recursos GTK, iconos y plugin ONLYOFFICE. Requiere entorno MSYS2 UCRT64 y ejecutable compilado.

## Herramientas runtime adicionales

- `python3` (Linux) / `python` (Windows) para scripts de exportación OOXML.
- `qpdf` y `poppler-utils` para exportación PDF.
- `x2t` y recursos de ONLYOFFICE para miniaturas PPTX/PPTM en Linux y fallback Windows.
- `pdftoppm` para rasterizar PDF a miniaturas donde se utiliza.

No todas estas herramientas son dependencias de CMake; algunas se necesitan solo para operaciones concretas.

## Configuración

`ConfigManager` gestiona `config.json` del usuario. `ui.export_directory` personaliza la carpeta de capturas; vacía usa el directorio de imágenes del sistema. No se documentan variables de entorno de aplicación como API estable salvo las variables estándar de XDG/MSYS2 usadas por los backends y scripts.
