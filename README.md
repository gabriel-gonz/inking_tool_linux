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

## Instalación

### Linux (paquete `.deb`)

Genera el paquete (queda en `build/packages/`):

```bash
packaging/linux/build-deb.sh
```

Instálalo con doble clic o desde la terminal:

```bash
sudo apt install ./build/packages/mint-ink-toolbar_1.3.0_amd64.deb
```

El paquete instala el binario en `/usr/bin`, el lanzador en `/usr/share/applications` y los iconos en `/usr/share/icons/hicolor`, y resuelve automáticamente las dependencias de GTK3, Cairo, X11 y libnotify.

> El `.deb` se genera para la base de la distribución donde compilas: en Linux Mint 22 / Ubuntu 24.04 requiere `glibc >= 2.38`. Si necesitas Mint 21 / Ubuntu 22.04, compílalo en un contenedor de esa versión. La aplicación sigue necesitando una sesión **X11/Xorg**, no Wayland.

Alternativa manual sin paquete:

```bash
cmake --install build --prefix "$HOME/.local"
```

### Windows (instalador NSIS)

Desde la terminal **MSYS2 UCRT64**, después de compilar:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-nsis zip
packaging/windows/build-installer.sh
```

Se generan en `build-win/packages/`:

- `MintInkToolbar-1.3.0-setup.exe`: instalador con accesos en el menú Inicio y el escritorio, y desinstalador.
- `MintInkToolbar-1.3.0-portable.zip`: versión portable; ejecuta `mint-ink-toolbar.exe` desde la carpeta descomprimida.

El script copia con `ldd` todas las DLL de MSYS2 y el runtime de GTK (esquemas de GSettings, iconos, temas y cargadores de gdk-pixbuf), así que el equipo de destino **no necesita MSYS2**. Pruébalo en una máquina virtual limpia antes de distribuir; el instalador no está firmado y SmartScreen mostrará un aviso.

## Capturas de pantalla

El botón 📷 (o el método `ExportSnapshot`) guarda un PNG con las anotaciones en la carpeta de imágenes del sistema y, además, lo copia al portapapeles:

- **Linux**: `~/Imágenes/Mint Ink Toolbar/` según `XDG_PICTURES_DIR` (puede ser `~/Pictures` en un sistema en inglés).
- **Windows**: `C:\Users\<usuario>\Imágenes\Mint Ink Toolbar\` (la carpeta localizada que reporta el sistema, también si está redirigida a OneDrive).

Los nombres de carpeta localizados (`Imágenes`, `Pictures`, etc.) se resuelven con las APIs del sistema, nunca con rutas fijas. El nombre del archivo es `annotation_YYYYMMDD_HHMMSS.png`.

La opción `ui.export_directory` de `config.json` permite fijar otra carpeta; si queda vacía (valor por defecto), se usa la carpeta de imágenes del sistema. En Linux el portapapeles lo mantiene la aplicación mientras está en ejecución; si la cierras, el contenido puede perderse salvo que haya un gestor de portapapeles.

## Nueva diapositiva y página

El botón `＋` de la barra inserta contenido en la aplicación que tiene el foco. El atajo se elige según la ventana activa:

| Aplicación activa | Clic izquierdo (acción por defecto) | Menú → Nueva diapositiva | Menú → Nueva página |
|---|---|---|---|
| DeckCraft | `Ctrl+Shift+N` | `Ctrl+Shift+N` | No hace nada |
| WordCraft | `Ctrl+Enter` | No hace nada | `Ctrl+Enter` |
| Otras (PowerPoint, Impress, Word, Writer, Google Slides/Docs…) | `Ctrl+M` | `Ctrl+M` | `Ctrl+Enter` |

La aplicación se reconoce por su clase de ventana o título (`ai.storyteller.deckcraft` / `ai.storyteller.wordcraft`). La combinación se inyecta con `XTest` en Linux y `SendInput` en Windows. La aplicación de destino debe estar en modo edición y tener el foco. Si ya hay una presentación en marcha, el botón `＋` sale de ella, inserta la diapositiva justo después de la visible, recoloca los trazos de las páginas posteriores y vuelve a presentar en la diapositiva nueva (en OnlyOffice, que sólo sabe iniciar desde la primera, se avanza con `AvPág` hasta ella). En Linux con Wayland nativo `XTest` no puede enviar teclas a aplicaciones Wayland (usa una sesión X11 o aplicaciones XWayland). En Windows, si la aplicación destino se ejecuta como administrador y Mint Ink no, `SendInput` puede ignorarse.

## Integración con DeckCraft (Linux Mint / X11)

DeckCraft necesita iniciar su servidor local de control para que Mint Ink pueda identificar con certeza la ruta de la presentación activa. La integración es opcional y se configura por usuario; no modifica archivos del sistema ni reinicia DeckCraft automáticamente.

Después de instalar Mint Ink Toolbar, ejecuta:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh
```

El asistente crea un lanzador auxiliar en `~/.local/bin` y un override del archivo `.desktop` de DeckCraft en `~/.local/share/applications`, conservando su ID, metadatos y códigos de apertura de archivos. Así se aplica tanto al abrir DeckCraft desde el menú como al hacer doble clic en un archivo PPTX (si el entorno de escritorio utiliza la asociación MIME habitual).

**Importante:** cierra DeckCraft por completo una vez y vuelve a abrirlo desde el menú o con doble clic en el PPTX. No se fuerza el cierre de instancias existentes para evitar perder trabajo. Si el programa ya está abierto sin el canal de control, el lanzador muestra un aviso en lugar de iniciar otra instancia no controlada. El canal local utiliza el puerto TCP 7979 en loopback (127.0.0.1).

Para deshacer la integración:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh --remove
```

La retirada restaura el manejador PPTX anterior cuando se había registrado y recupera el lanzador de usuario previo si existía. Si no había una asociación predeterminada previa, puede ser necesario elegirla de nuevo desde las propiedades de un archivo PPTX.

## Integración con ONLYOFFICE

En Linux Mint, Mint Ink incluye un complemento que comunica la diapositiva activa y sus identidades al puente local de la aplicación. Consulta [la guía del complemento](integrations/onlyoffice-plugin/README.md) para instalarlo manualmente, verificar la conexión y conocer sus límites. La API de ONLYOFFICE no expone una confirmación fiable de guardado ni el estado dirty; la validación del archivo en disco comprueba estabilidad y cantidad de diapositivas, pero no demuestra por sí sola que todos los cambios pendientes del editor se hayan guardado.

## Modo presentación

El botón de presentación (icono de pantalla con triángulo) aparece en la barra únicamente cuando se detecta un documento `.pptx`; con un `.pdf` o sin documento permanece oculto.

- **Clic izquierdo**: inicia la presentación desde la primera diapositiva (`F5`; en OnlyOffice `Ctrl+F5`).
- **Clic derecho**: inicia la presentación desde la diapositiva actual (`Shift+F5`). En OnlyOffice también usa `Ctrl+F5` (inicia desde la primera diapositiva, ya que OnlyOffice no tiene atajo para la diapositiva actual).
- **Segundo clic** (mientras está activo): sale del modo presentación (`Esc`).
- Solo envía teclas si la ventana enfocada pertenece a **PowerPoint**, **OnlyOffice**, **LibreOffice Impress** o **DeckCraft**; en otro caso muestra un aviso. Al cambiar de documento se reinicia el estado del botón.

## Ejecución

```bash
./build/mint-ink-toolbar          # Linux
./build-win/mint-ink-toolbar.exe  # Windows
```

## Lanzador `.desktop` (solo Linux)

El paquete `.deb` instala el lanzador automáticamente en `/usr/share/applications`. Para una instalación manual, copia el lanzador y el icono a tu perfil:

```bash
chmod +x packaging/mint-ink-toolbar.desktop
cp packaging/mint-ink-toolbar.desktop ~/.local/share/applications/
cp assets/icon-256.png ~/.local/share/icons/hicolor/256x256/apps/mint-ink-toolbar.png
```

El lanzador usa `Exec=mint-ink-toolbar`, por lo que el binario debe estar en el `PATH` (por ejemplo, copiado a `~/.local/bin` o `/usr/local/bin`). Si prefieres ejecutarlo desde otra ruta, ajusta la línea `Exec=` del archivo `.desktop` a la ruta absoluta del binario.

## Estructura del proyecto

```
assets/          Iconos de la aplicación (SVG, PNG e ICO)
assets/v1/       Ilustraciones fuente de la variante 1 de los iconos
assets/v2/       Ilustraciones fuente de la variante 2 de los iconos
assets/v3/       Ilustraciones fuente de la variante 3 de los iconos
assets/icons/    Iconos optimizados (64x64) usados por la barra flotante
src/core/        Lógica multiplataforma (estado, configuración, temporizador, borrador)
src/graphics/    Renderizado con Cairo (X11 y DIB de Win32)
src/platform/    Backends de plataforma: x11/ y win32/
src/ipc/         Control por D-Bus (Linux) y Win32 IPC (Windows)
src/ui/          Barra flotante, ventanas emergentes y visualización del temporizador
tests/           Pruebas unitarias y de integración
packaging/       Empaquetado: .desktop y DEB (debian/, linux/) e instalador NSIS (windows/)
packaging/icon/  Generador reproducible de los iconos raster
```

Los directorios de compilación (`build/`, `build-linux/`, `build-win/`) y los respaldos `*.bak` están excluidos por `.gitignore`.

Los iconos de `assets/` se regeneran con `python3 packaging/icon/generate-icons.py` (requiere Pillow; el SVG es la fuente del diseño).

Los iconos de los botones de la barra viven en `assets/icons/` (18 PNG de 64x64 generados sobre una rejilla de 24, ~36 KB en total). El set activo es el **plano sólido**: silueta blanca rellena con acentos de color semánticos, pensado para leerse sobre el fondo normal (`#31363b`), el hover (`#42484f`) y el azul de herramienta activa (`#2563eb`). Para regenerarlos o comparar los tres tratamientos disponibles:

```bash
python3 packaging/icon/generate-toolbar-icons.py                 # set activo (sólido)
python3 packaging/icon/generate-toolbar-icons.py --style line    # contorno blanco + acentos
python3 packaging/icon/generate-toolbar-icons.py --style color   # cuerpo de color + halo blanco

# las tres propuestas y sus hojas de contactos
python3 packaging/icon/generate-toolbar-icons.py --style all \
    --out /tmp/propuestas --preview /tmp/propuestas
```

El generador solo necesita Pillow. La aplicación carga siempre `assets/icons/`; las ilustraciones originales no se incluyen en el `.deb` ni en el ZIP de Windows.
