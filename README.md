# Mint Ink Toolbar

**Mint Ink Toolbar 1.3.0** es una aplicación de escritorio nativa C++20 para anotación manuscrita sobre el escritorio y presentaciones, pizarra y temporizador. Utiliza GTK3, Cairo y backends X11 (Linux) y Win32 (Windows).

> Esta documentación describe `release/v1.3.0` (código revisado en el commit `87682d8`). La regresión de sincronización de trazos en ONLYOFFICE y DeckCraft ([#8](https://github.com/gabriel-gonz/inking_tool_linux/issues/8)) está corregida y cerrada; los límites de lo probado figuran en [pruebas](docs/testing.md).

## Funcionalidades

- Barra flotante con lápiz, resaltador, borrador, puntero/láser, resaltador de cursor y controles de interacción.
- Pizarra, deshacer/rehacer y temporizador de presentación.
- Captura PNG con anotaciones y copia al portapapeles.
- Sesión de presentación con trazos por página/diapositiva.
- Inserción de nueva diapositiva/página mediante atajos adaptados a la aplicación enfocada.
- Exportación de anotaciones a PPTX y PPTM. El guardado en PDF no está disponible en 1.3.0.
- Aviso de trazos sin guardar al iniciar la presentación, antes de salir de ella, al cerrar el documento y al cerrar Mint Ink, tanto desde la barra como desde el teclado o el propio editor.
- Al cambiar de presentación, los trazos sin guardar se conservan y vuelven al regresar a ella.
- Detección de editores y adaptadores específicos para PowerPoint, DeckCraft y ONLYOFFICE; reconocimiento de Impress para acciones generales de presentación.

## Plataformas

- **Linux Mint / Ubuntu:** sesión X11/Xorg (Cinnamon, MATE, Xfce). La aplicación detecta Wayland y se cierra con un mensaje; Wayland nativo no está soportado.
- **Windows 10/11:** backend Win32, compilación y empaquetado mediante MSYS2 UCRT64.

## Requisitos y compilación rápida

### Linux

```bash
sudo apt update
sudo apt install -y cmake ninja-build pkg-config g++ \
  libgtk-3-dev libcairo2-dev libx11-dev libxfixes-dev libxi-dev \
  libxrandr-dev libxrender-dev libxtst-dev libnotify-dev \
  libglib2.0-dev nlohmann-json3-dev libgtest-dev \
  xvfb xauth dbus-x11 picom xclip
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/mint-ink-toolbar
```

### Windows (MSYS2 UCRT64)

```bash
pacman -Syu
pacman -S --needed mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-gtk3 \
  mingw-w64-ucrt-x86_64-cairo mingw-w64-ucrt-x86_64-nlohmann-json \
  mingw-w64-ucrt-x86_64-gtest
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
./build-win/mint-ink-toolbar.exe
```

Consulta [building](docs/building.md) para instalación y empaquetado.

## Pruebas

```bash
ctest --test-dir build --output-on-failure
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
# Windows
ctest --test-dir build-win --output-on-failure
```

La integración headless X11 solo se ejecuta en Linux. La CI define jobs Linux y Windows, y ambos pasaron en `87682d8`; consulta el resultado vigente en [GitHub Actions](https://github.com/gabriel-gonz/inking_tool_linux/actions).

## Estado de integraciones

| Aplicación | Estado en esta revisión |
|---|---|
| PowerPoint (Windows) | Backend COM implementado; sincronización de diapositivas previamente validada. |
| ONLYOFFICE Desktop Editors | Sincronización y guardado en el editor mediante el complemento y un puente local (Linux). |
| DeckCraft | Sincronización y guardado en el editor mediante CLI/control (Linux). |
| LibreOffice Impress | Reconocido como anfitrión para acciones genéricas; no asumir paridad de sincronización/guardado. |

La CI no sustituye las pruebas manuales de ventanas, eventos de plugins y selección real de diapositivas.

## Documentación técnica

- [Requisitos y alcance](docs/requirements.md)
- [Arquitectura](docs/architecture.md)
- [Guía de uso](docs/usage.md)
- [Desarrollo](docs/development.md)
- [Compilación e instalación](docs/building.md)
- [Pruebas](docs/testing.md)
- [Integraciones](docs/integrations.md)
- [Persistencia y exportación](docs/persistence.md)
- [Decisiones y backlog](docs/decisions-and-backlog.md)
- [Roadmap](docs/roadmap.md)

## Estructura

```
src/core/        Lógica compartida, sesión, identidades y matching visual
src/graphics/    Renderizado Cairo
src/ui/          Barra flotante, popovers y temporizador
src/platform/    Backends X11/Win32 y adaptadores de editores
src/ipc/         D-Bus y Win32 IPC
src/export/      Miniaturas y exportación PPTX/PPTM
integrations/    Plugin ONLYOFFICE
tests/           Pruebas unitarias e integración X11 headless
packaging/       Scripts DEB, NSIS, runtime e integración DeckCraft
assets/          Iconos y recursos
```

## Versión y licencia

La versión declarada en CMake y utilizada por CPack/scripts es **1.3.0**. No se encontró un archivo LICENSE en el árbol auditado; confirmar el régimen de licencia antes de redistribuir.
