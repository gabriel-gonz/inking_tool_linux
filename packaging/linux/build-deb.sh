#!/usr/bin/env bash
# Compila y genera el paquete .deb de Mint Ink Toolbar.
#
# Uso (desde la raíz del repositorio):
#   packaging/linux/build-deb.sh
#
# Variables opcionales: BUILD_DIR, OUT_DIR, SKIP_BUILD=1.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
BUILD_DIR=${BUILD_DIR:-$ROOT/build}
OUT_DIR=${OUT_DIR:-$BUILD_DIR/packages}

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    GENERATOR_ARGS=()
    if command -v ninja >/dev/null 2>&1 && [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
        GENERATOR_ARGS=(-G Ninja)
    fi
    cmake -S "$ROOT" -B "$BUILD_DIR" "${GENERATOR_ARGS[@]}" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$BUILD_DIR"
fi

if [ ! -f "$BUILD_DIR/CPackConfig.cmake" ]; then
    echo "error: falta $BUILD_DIR/CPackConfig.cmake; vuelve a configurar con cmake." >&2
    exit 1
fi

mkdir -p "$OUT_DIR"
cpack --config "$BUILD_DIR/CPackConfig.cmake" -B "$OUT_DIR"

echo
echo "Paquete generado en $OUT_DIR"
