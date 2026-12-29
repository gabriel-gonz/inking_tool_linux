# Desarrollo

## Stack de la rama

- C++20, CMake 3.20+.
- GTK3 y Cairo.
- nlohmann-json y Threads.
- GoogleTest para pruebas unitarias.
- Linux: GIO/GIO Unix, X11, XFixes, XI, XRandR, XRender, XTest y libnotify.
- Windows: Win32, COM/Automation, OLE y bibliotecas del sistema.
- Integraciones Linux: DeckCraft CLI y plugin ONLYOFFICE (JavaScript).
- Herramientas auxiliares: Python 3 para OOXML/inspección/conversión, x2t de ONLYOFFICE para renderizado de miniaturas cuando corresponde.

## Compilar

Ver [building](building.md). CMake define `mint_ink_core`, el ejecutable `mint-ink-toolbar` y, con BUILD_TESTING, `mint_ink_core_tests`.

## Responsabilidades

- `src/core`: estado y políticas neutrales de la aplicación.
- `src/platform`: detección y APIs de SO/editor.
- `src/export`: persistencia y miniaturas.
- `integrations/onlyoffice-plugin`: API JavaScript del editor y transporte al puente local.

## Reglas de arquitectura

1. Mantener la reconciliación de IDs en `PresentationSession` / `SlideIdentityReconciler`.
2. No duplicar reglas de identidad en los adaptadores.
3. No tratar título/clase de ventana como prueba de documento listo.
4. Adaptadores deben confirmar documento/selección antes de asociar trazos.
5. Cada editor define su semántica de guardado y su señal de éxito.
6. No limpiar anotaciones antes de confirmar guardado según el contrato del editor.
7. Mantener PowerPoint estable al corregir regresiones de otros editores.

## Añadir o cambiar un adaptador

1. Documentar datos disponibles del host: ruta, selección, IDs, total y dirty/ack.
2. Implementar el transporte específico en `src/platform/<host>`.
3. Devolver valores neutrales al core.
4. Delegar el cambio de página y la reconciliación al objeto de sesión.
5. Definir explícitamente límites de seguridad y confirmación de guardado.
6. Añadir tests unitarios del parser/normalización y pruebas reales del editor.
7. Actualizar la matriz de [integraciones](integrations.md).

## ONLYOFFICE

El puente local se compila solo en Linux. Escucha en 127.0.0.1:17643. El plugin usa API de ONLYOFFICE para obtener el índice/IDs. El token de protocolo no es secreto; no introducir datos del documento en logs o transporte. La autenticación fuerte con nonce sigue pendiente.

## DeckCraft

Las invocaciones CLI deben especificar `--port 7979`. Validar que el documento activo corresponda al archivo esperado antes de guardar. Al guardar, el adaptador inserta los trazos, restaura la selección del usuario y retira lo insertado si no puede confirmar el guardado.

## Calidad y Git

Antes de publicar:
- `git diff --check`
- build Linux y Windows
- `ctest --output-on-failure`
- integración headless X11
- pruebas manuales reales para cambios de host
- revisar que documentación y matriz no presenten CI como prueba de integración con editores.

Mantener cambios de documentación en rama separada de cambios funcionales.
