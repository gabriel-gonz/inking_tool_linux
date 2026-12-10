#!/usr/bin/env bash
# Genera el instalador NSIS y el ZIP portable de Mint Ink Toolbar.
#
# Requisitos (terminal "MSYS2 UCRT64"):
#   pacman -S --needed mingw-w64-ucrt-x86_64-nsis zip
#   cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-win
#
# Uso (desde la raíz del repositorio):
#   packaging/windows/build-installer.sh
#
# Variables opcionales: BUILD_DIR, OUT_DIR, SKIP_BUILD=1.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
BUILD_DIR=${BUILD_DIR:-$ROOT/build-win}
OUT_DIR=${OUT_DIR:-$BUILD_DIR/packages}
DIST_DIR=${DIST_DIR:-$BUILD_DIR/dist}

VERSION=$(sed -n 's/^project(mint_ink_toolbar VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")
if [ -z "$VERSION" ]; then
    echo "error: no se pudo leer la versión de CMakeLists.txt" >&2
    exit 1
fi

if ! command -v makensis >/dev/null 2>&1; then
    echo "error: falta makensis. Instálalo con:" >&2
    echo "  pacman -S --needed mingw-w64-ucrt-x86_64-nsis" >&2
    exit 1
fi

if ! command -v zip >/dev/null 2>&1; then
    echo "error: falta zip. Instálalo con: pacman -S --needed zip" >&2
    exit 1
fi

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    GENERATOR_ARGS=()
    if command -v ninja >/dev/null 2>&1 && [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
        GENERATOR_ARGS=(-G Ninja)
    fi
    cmake -S "$ROOT" -B "$BUILD_DIR" "${GENERATOR_ARGS[@]}" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$BUILD_DIR"
fi

EXE="$BUILD_DIR/mint-ink-toolbar.exe"
if [ ! -f "$EXE" ]; then
    echo "error: no existe $EXE; compila antes el proyecto." >&2
    exit 1
fi

rm -rf "$DIST_DIR"
"$ROOT/packaging/windows/bundle-runtime.sh" "$EXE" "$DIST_DIR"

mkdir -p "$OUT_DIR"
SETUP="$OUT_DIR/MintInkToolbar-$VERSION-setup.exe"
PORTABLE="$OUT_DIR/MintInkToolbar-$VERSION-portable.zip"

echo "==> Generando instalador NSIS"
makensis -V2 \
    -DAPP_VERSION="$VERSION" \
    -DAPP_ICON="$(cygpath -w "$ROOT/assets/mint-ink-toolbar.ico")" \
    -DSRC_DIR="$(cygpath -w "$DIST_DIR")" \
    -DOUTFILE="$(cygpath -w "$SETUP")" \
    "$ROOT/packaging/windows/installer.nsi"

echo "==> Generando ZIP portable"
rm -f "$PORTABLE"
( cd "$DIST_DIR" && zip -r -9 "$PORTABLE" . >/dev/null )

echo
echo "Listo:"
echo "  $SETUP"
echo "  $PORTABLE"
