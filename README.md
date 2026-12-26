# Mint Ink Toolbar

Aplicación de escritorio nativa **C++20** para anotación en pantalla, pizarra y temporizador de presentaciones. La interfaz usa GTK3, el renderizado Cairo y backends nativos X11 (Linux) y Win32 (Windows).

> Documentación técnica correspondiente a la rama `release/v1.3.0`. La versión declarada en `CMakeLists.txt` de esta rama todavía es `1.2.0`; consulta `docs/decisions-and-backlog.md` para el hallazgo.

## Capacidades principales

- Barra flotante de anotación con lápiz, resaltador, borrador y control de interacción.
- Pizarra y temporizador de presentación.
- Captura PNG y exportación de anotaciones por página.
- Sesión de presentación con trazos por diapositiva.
- Sincronización por identidad estable al insertar, eliminar o reordenar diapositivas cuando el anfitrión proporciona IDs.
- Integraciones específicas con PowerPoint, DeckCraft y ONLYOFFICE.
- Control externo mediante D-Bus en Linux e IPC Win32.

## Plataformas

- Linux Mint / Ubuntu sobre X11/Xorg.
- Windows 10/11 con backend Win32.

Wayland nativo no está soportado por el backend X11 actual.

## Inicio rápido

### Linux

```bash
sudo apt update
sudo apt install -y cmake ninja-build pkg-config libgtk-3-dev libcairo2-dev \
  libx11-dev libxfixes-dev libxi-dev libxrandr-dev libxrender-dev libxtst-dev \
  libnotify-dev libglib2.0-dev nlohmann-json3-dev libgtest-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/mint-ink-toolbar
```

### Windows

Usa MSYS2 UCRT64:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-toolchain mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-gtk3 mingw-w64-ucrt-x86_64-nlohmann-json \
  mingw-w64-ucrt-x86_64-gtest
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
./build-win/mint-ink-toolbar.exe
```

## Pruebas

```bash
ctest --test-dir build --output-on-failure
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

En Windows, ejecutar `ctest --test-dir build-win --output-on-failure`.

## Documentación

- [Requisitos](docs/requirements.md)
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
src/core/          Lógica compartida y sesión de presentación
src/graphics/      Renderizado Cairo
src/ui/            Barra, popovers y temporizador
src/platform/      Backends X11, Win32 y adaptadores de editores
src/ipc/           D-Bus / Win32 IPC
src/export/        Miniaturas y exportación
integrations/      Plugin ONLYOFFICE
tests/             Pruebas unitarias e integración
packaging/         Scripts y recursos de distribución
docs/              Documentación técnica
```

## Integraciones y persistencia

Consulta [Integraciones](docs/integrations.md) para los límites específicos de cada editor y [Persistencia](docs/persistence.md) para el flujo de exportación PDF/PPTX/PPTM. El exportador PPTX/PPTM inserta las anotaciones como imágenes PNG; la conservación de trazos vectoriales editables está fuera del alcance actual.

## Licencia

Consulta el archivo de licencia del repositorio.
