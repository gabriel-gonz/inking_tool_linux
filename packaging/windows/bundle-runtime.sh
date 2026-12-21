#!/usr/bin/env bash
# Copia el ejecutable y todo el runtime necesario de GTK3/Cairo a un directorio
# listo para distribuir (instalador NSIS y ZIP portable).
#
# Uso (desde la terminal "MSYS2 UCRT64", en la raíz del repositorio):
#   packaging/windows/bundle-runtime.sh <mint-ink-toolbar.exe> <directorio-destino>
#
# Ejemplo:
#   packaging/windows/bundle-runtime.sh build-win/mint-ink-toolbar.exe build-win/dist
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "Uso: $0 <ruta-mint-ink-toolbar.exe> <directorio-destino>" >&2
    exit 2
fi

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
EXE=$1
DIST=$2

if [ ! -f "$EXE" ]; then
    echo "error: no existe el ejecutable '$EXE'. Compílalo antes con cmake --build build-win." >&2
    exit 1
fi

if [ -z "${MINGW_PREFIX:-}" ] || [[ "$MINGW_PREFIX" != *"ucrt64"* ]]; then
    echo "error: ejecuta este script desde la terminal 'MSYS2 UCRT64' (MINGW_PREFIX=$MINGW_PREFIX)." >&2
    exit 1
fi

if ! command -v ldd >/dev/null 2>&1; then
    echo "error: no se encontró ldd; usa la terminal MSYS2 UCRT64." >&2
    exit 1
fi

mkdir -p "$DIST"
DIST=$(cd "$DIST" && pwd)

echo "==> Copiando ejecutable a $DIST"
cp -f "$EXE" "$DIST/"

echo "==> Copiando plugin de sincronización ONLYOFFICE"
if [ -d "$ROOT/integrations/onlyoffice-plugin" ]; then
    cp -a "$ROOT/integrations/onlyoffice-plugin" "$DIST/onlyoffice-plugin"
else
    echo "   error: falta $ROOT/integrations/onlyoffice-plugin." >&2
    exit 1
fi

echo "==> Copiando iconos de la interfaz"
mkdir -p "$DIST/assets"
if [ -d "$ROOT/assets/icons" ]; then
    cp -a "$ROOT/assets/icons" "$DIST/assets/"
else
    echo "   error: falta $ROOT/assets/icons." >&2
    echo "          Ejecuta: python3 packaging/icon/optimize-toolbar-icons.py" >&2
    exit 1
fi

declare -A copied=()

# ldd puede devolver rutas estilo MSYS (/ucrt64/bin/...) o de Windows
# (C:/msys64/ucrt64/bin/...), así que se aceptan ambas formas.
collect_linked_dlls() {
    ldd "$1" 2>/dev/null | sed -n \
        -e 's#.*=> \(/.*\.dll\).*#\1#p' \
        -e 's#.*=> \([A-Za-z]:[\\/].*\.dll\).*#\1#p' \
        -e 's#^[[:space:]]*\(/.*\.dll\).*#\1#p' \
        -e 's#^[[:space:]]*\([A-Za-z]:[\\/].*\.dll\).*#\1#p'
}

copy_dependencies() {
    local file=$1 raw dep name
    while IFS= read -r raw; do
        [ -n "$raw" ] || continue
        dep=$(cygpath -u "$raw" 2>/dev/null || printf '%s' "$raw")

        # Las DLL del sistema ya están en el equipo de destino.
        case "${dep,,}" in
            /?/[Ww]indows/*) continue ;;
        esac
        [ -f "$dep" ] || continue

        name=$(basename "$dep")
        if [ -z "${copied[$name]:-}" ]; then
            copied[$name]=1
            cp -f "$dep" "$DIST/$name"
            copy_dependencies "$DIST/$name"
        fi
    done < <(collect_linked_dlls "$file")
}

echo "==> Copiando DLLs (recursivo con ldd)"
copy_dependencies "$DIST/$(basename "$EXE")"

echo "==> Copiando datos de GTK (iconos, temas, esquemas, cargadores de imágenes)"
copy_runtime_dir() {
    local rel=$1 src="$MINGW_PREFIX/$1"
    if [ -e "$src" ]; then
        mkdir -p "$DIST/$(dirname "$rel")"
        cp -a "$src" "$DIST/$(dirname "$rel")/"
    else
        echo "   aviso: no existe $src (se omite)"
    fi
}

copy_runtime_dir "share/glib-2.0"
copy_runtime_dir "share/icons/Adwaita"
copy_runtime_dir "share/icons/hicolor"
copy_runtime_dir "share/themes"
copy_runtime_dir "lib/gdk-pixbuf-2.0"
copy_runtime_dir "share/locale/es"

SCHEMAS="$DIST/share/glib-2.0/schemas"
if [ -d "$SCHEMAS" ] && [ ! -f "$SCHEMAS/gschemas.compiled" ]; then
    if [ -x "$MINGW_PREFIX/bin/glib-compile-schemas.exe" ]; then
        echo "==> Compilando esquemas de GSettings"
        "$MINGW_PREFIX/bin/glib-compile-schemas.exe" "$SCHEMAS"
    else
        echo "   aviso: falta glib-compile-schemas.exe; algunas opciones de GTK podrían fallar."
    fi
fi

LOADERS=$(find "$DIST/lib/gdk-pixbuf-2.0" -maxdepth 2 -type d -name loaders 2>/dev/null | head -n 1 || true)
if [ -n "$LOADERS" ]; then
    echo "==> Copiando dependencias de los cargadores de imágenes"
    for loader in "$LOADERS"/*.dll; do
        [ -e "$loader" ] && copy_dependencies "$loader"
    done

    if [ -x "$MINGW_PREFIX/bin/gdk-pixbuf-query-loaders.exe" ]; then
        echo "==> Generando loaders.cache con rutas relativas"
        REL_LOADERS=${LOADERS#"$DIST/"}
        ( cd "$DIST" && "$MINGW_PREFIX/bin/gdk-pixbuf-query-loaders.exe" "$REL_LOADERS"/*.dll \
            > "$REL_LOADERS/loaders.cache" )
        # gdk-pixbuf-query-loaders puede escribir rutas absolutas de la máquina
        # de compilación. Se normalizan a rutas relativas para que el paquete
        # sea reubicable. (Con awk, la "\" final era una regex inválida.)
        ABS_WIN=$(cygpath -m "$DIST")
        while IFS= read -r line; do
            line=${line//\\//}
            line=${line//"$ABS_WIN/"/}
            printf '%s\n' "$line"
        done < "$LOADERS/loaders.cache" > "$LOADERS/loaders.cache.tmp"
        mv -f "$LOADERS/loaders.cache.tmp" "$LOADERS/loaders.cache"

        if grep -qiF "$ABS_WIN" "$LOADERS/loaders.cache"; then
            echo "   aviso: loaders.cache aún contiene rutas absolutas de build ($ABS_WIN)." >&2
        fi
    else
        echo "   aviso: falta gdk-pixbuf-query-loaders.exe; los iconos SVG podrían no verse."
    fi
else
    echo "   aviso: no se encontraron cargadores de gdk-pixbuf; los iconos SVG podrían no verse."
fi

echo "==> Runtime preparado en $DIST ($(du -sh "$DIST" | cut -f1), ${#copied[@]} DLLs)"
