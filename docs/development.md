# Desarrollo

## Stack verificado en la rama

- C++20.
- CMake 3.20+.
- GTK3 para interfaz.
- Cairo para renderizado.
- nlohmann-json.
- GoogleTest para pruebas.
- X11/XFixes/XInput/XRandR/XRender/XTest y GIO/libnotify en Linux.
- APIs Win32, COM y bibliotecas del sistema en Windows.

La versión del proyecto declarada por CMake es 1.2.0 aunque la rama se llama `release/v1.3.0`; no asumir que esos valores son equivalentes.

## Estructura

Consulta [arquitectura](architecture.md). Los principales directorios son `src/core`, `src/ui`, `src/graphics`, `src/platform`, `src/ipc`, `src/export`, `integrations`, `tests` y `packaging`.

## Configurar, compilar y probar

Los comandos completos y dependencias están en [building](building.md).

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Integración headless Linux:

```bash
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

## Convenciones de arquitectura

- Mantener lógica reusable en `src/core`.
- Mantener APIs específicas de editor en adaptadores.
- No duplicar reglas de identidad en cada editor.
- Los adaptadores deben devolver resultados neutrales al core.
- No tratar una detección de título como prueba suficiente de que el documento está listo.
- Distinguir solicitud de guardado, confirmación del anfitrión y estabilidad del archivo.
- Añadir tests unitarios para reglas deterministas y pruebas de integración para APIs externas.

## Añadir o modificar una integración

1. Identificar qué información fiable proporciona el editor: ruta, ventana, diapositiva activa, IDs y señal de guardado.
2. Implementar el transporte/API en el directorio del adaptador de ese editor.
3. Convertir la respuesta a un tipo neutral compartido.
4. Delegar la asignación y reconciliación de trazos en `PresentationSession` y `SlideIdentityReconciler`.
5. Definir qué significa éxito de guardado para ese editor.
6. Añadir pruebas de parseo/errores/selección y un procedimiento manual reproducible.
7. Documentar explícitamente capacidades no soportadas.

## Diagnóstico

- Linux: logs estándar de la aplicación, herramientas X11, D-Bus y logs del editor.
- Windows: diagnósticos de Win32/COM y logs de la aplicación.
- Para problemas de guardado, conservar el PPTX original, copia resultante, logs y secuencia de operaciones.

## Git

Trabajar en ramas temáticas separadas. No mezclar documentación con cambios funcionales salvo que el alcance lo requiera. Antes de publicar, comprobar `git diff --check`, ejecutar tests y revisar que los archivos de build/temporales no se hayan añadido.
