# Arquitectura

## Alcance de esta descripción

Código de `release/v1.3.0`, commit `87682d8`. Aplicación nativa C++20, GTK3 y Cairo; no es el prototipo Python/PySide6.

## Capas y módulos

| Directorio / componente | Responsabilidad |
|---|---|
| `src/core/` | Configuración, canvas, herramientas, borrador, temporizador, sesión, identidad de diapositivas, parser de títulos y matching visual. |
| `src/graphics/` | Renderizado de trazos con Cairo. |
| `src/ui/` | Barra flotante, ventanas emergentes y HUD del temporizador. |
| `src/platform/x11/` | Overlay, entrada, monitores, hotkeys, directorios y detección en X11. |
| `src/platform/win32/` | Equivalentes Win32 y automatización COM de PowerPoint. |
| `src/platform/deckcraft/` | CLI/control de DeckCraft: documento activo, selección e invocación de guardado. |
| `src/platform/onlyoffice/` | Puente HTTP local del plugin, fachada y coordinador de guardado ONLYOFFICE. |
| `src/ipc/` | D-Bus (Linux) e IPC Win32. |
| `src/export/` | Capturas de trazos, miniaturas y exportación PPTX/PPTM. |
| `integrations/onlyoffice-plugin/` | Complemento JavaScript para comunicar selección e IDs de diapositivas. |
| `tests/` | GoogleTest y prueba de integración X11 headless. |
| `packaging/` | Scripts DEB, NSIS/runtime y lanzador auxiliar DeckCraft. |

## Flujo general

```mermaid
flowchart TD
    UI[GTK toolbar / HUD] --> STATE[CanvasState]
    STATE --> RENDER[CairoRenderer]
    RENDER --> OVERLAY[X11 / Win32 overlay]
    DETECT[Platform document detector] --> HOST[Host-specific adapter]
    HOST --> SESSION[PresentationSession]
    SESSION --> IDS[SlideIdentityReconciler]
    SESSION --> MATCH[VisualPageMatcher]
    SESSION --> EXPORT[PresentationExporter]
    IPC[D-Bus / Win32 IPC] --> UI
    IPC --> STATE
```

## Sesión y anotaciones

`PresentationSession` mantiene el documento detectado, página actual, total de páginas, mapa de `PageAnnotations`, secuencia de IDs del host e ID actual. Cada página almacena geometría de referencia y trazos vectoriales en memoria.

`DetectedDocument::valid()` requiere ruta no vacía y formato reconocido (PDF/PPTX/PPTM). Un título de ventana que parezca un PPTX no basta para habilitar la sesión.

## Aviso de trazos sin guardar

- `core/presence_tracker.hpp`: confirma entre sondeos que una proyección aparece o desaparece y que un documento se cierra; también calcula la ruta del archivo de bloqueo `.~lock.*#`.
- `ui/save_prompt`: diálogo sin foco y fuera del gestor de ventanas, para mostrarse sobre la proyección sin desviar las teclas.
- `DocumentDetector` (`is_window_open`, `is_slideshow_visible`, `is_slideshow_focused`): sondas de ventana en X11 y Win32.
- `GlobalHotkeys::set_escape_guard`: retiene Esc solo con la proyección enfocada y trazos pendientes, y lo libera antes de reenviarlo.
- `main.cpp` coordina: el sondeo de 250 ms sigue la proyección, el cierre de documentos y las presentaciones apartadas.

## Identidad de diapositivas

`SlideIdentityReconciler` contiene la política común de reconciliación, separada de los adaptadores. El host puede entregar una secuencia ordenada de IDs estables. La sesión reindexa las anotaciones para inserción, eliminación y reordenamiento; secuencias vacías, duplicadas o con IDs en blanco se rechazan. No se deben inferir identidades no confirmadas.

El core tiene pruebas unitarias para reordenamiento, inserción, eliminación y selección basada en IDs. Esto valida la política en memoria, no el ciclo de vida real de eventos de cada editor.

## Adaptadores y patrón arquitectónico

El código aplica una separación tipo **Adapter**: cada integración traduce una API/CLI/eventos externos a un contrato que consume el core. No hay evidencia suficiente para afirmar que todo el sistema implemente un patrón Strategy o una Factory formal.

- PowerPoint: backend Win32/COM.
- DeckCraft: `DeckCraftAdapter` con CLI JSON.
- ONLYOFFICE: `OnlyOfficeAdapter` compone puente de plugin y coordinador de guardado.
- Impress: clasificador de anfitrión y acciones generales; no existe en los archivos revisados un adaptador equivalente para consulta de selección y guardado.

## Matching visual y miniaturas

`ThumbnailLoader` cuenta las diapositivas desde `ppt/presentation.xml` y sus relaciones. En Windows intenta exportar PNG/PDF desde PowerPoint COM y usa ONLYOFFICE `x2t` como alternativa. En Linux convierte OOXML con `x2t`; después rasteriza el PDF para generar miniaturas. En Flatpak, el conversor se ejecuta dentro del sandbox.

`VisualPageMatcher` compara capturas en escala de grises con miniaturas usando correlación cruzada normalizada. En ONLYOFFICE se utiliza como mecanismo visual auxiliar, particularmente durante modo presentación. El resultado depende de capturas/miniaturas y no sustituye un ID estable fiable.

## Secuencia de selección de diapositiva

```mermaid
sequenceDiagram
    participant Host as Editor
    participant Adapter as Host adapter / plugin
    participant Session as PresentationSession
    participant Core as SlideIdentityReconciler
    participant Canvas as CanvasState
    Host->>Adapter: active slide + ordered IDs (si disponibles)
    Adapter->>Session: confirmed page and IDs
    Session->>Session: sync current page strokes
    Session->>Core: previous IDs + new ordered IDs
    Core-->>Session: remapped PageAnnotations
    Session->>Canvas: restore strokes for selected identity
```

El diagrama describe el contrato del flujo en el core. Los tests unitarios no ejercitan los editores reales: ver [pruebas](testing.md).

## Persistencia

PPTX/PPTM: C++ renderiza cada página tocada a PNG y ejecuta un script Python que modifica el paquete OOXML. El exportador resuelve orden de diapositivas mediante relaciones, gestiona relaciones y tipos de contenido, valida XML/ZIP y preserva declaraciones VBA. El resultado se escribe en temporal y se instala en la ruta original con respaldo y rollback en caso de fallo.

PDF: el guardado está bloqueado en 1.3.0.

Con la presentación abierta, los trazos se guardan desde el propio editor: PowerPoint por COM; DeckCraft y ONLYOFFICE insertando las capas que agrupa `core/ink_layer_plan` y genera `export/ink_layer_files`. La pizarra solo se limpia tras confirmar el guardado (ver [persistencia](persistence.md)).

## Concurrencia y plataforma

La UI GTK integra callbacks de plataforma. En Windows, el sondeo periódico del anfitrión corre en un hilo aparte porque las llamadas COM esperan a PowerPoint. Linux usa X11/GIO/DBus; Windows Win32/COM. El puente ONLYOFFICE y DeckCraft solo se compilan en el target Linux según CMake. La política de identidad debe permanecer en el core, no duplicarse en adaptadores.
