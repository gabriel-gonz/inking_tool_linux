# Arquitectura de Mint Ink Toolbar

## 1. Alcance

Mint Ink Toolbar es una aplicación de escritorio nativa C++20 que dibuja una capa de anotación sobre el escritorio y mantiene trazos por página/diapositiva. La interfaz utiliza GTK3; el renderizado de trazos usa Cairo. La integración con el sistema operativo se separa entre X11 (Linux) y Win32 (Windows).

La arquitectura descrita corresponde al código de la rama `release/v1.3.0`. No debe confundirse con diseños anteriores basados en Python/PySide6.

## 2. Capas principales

| Área | Responsabilidad |
|---|---|
| `src/core/` | Estado del lienzo, trazos, borrador, temporizador, sesión de presentación, identidad de diapositivas, detección lógica de anfitrión y matching visual. |
| `src/graphics/` | Renderizado de la anotación con Cairo. |
| `src/ui/` | Barra flotante, popovers, ventanas auxiliares y visualización del temporizador. |
| `src/platform/x11/` | Ventanas, entrada, monitores, hotkeys, directorios y detección de documentos en X11. |
| `src/platform/win32/` | Equivalentes nativos Win32 y automatización COM de PowerPoint. |
| `src/platform/deckcraft/` | Comunicación con DeckCraft y consulta/guardado del documento activo. |
| `src/platform/onlyoffice/` | Puente de eventos del plugin y coordinación de guardado de ONLYOFFICE. |
| `src/ipc/` | Control externo: D-Bus en Linux y mecanismo IPC Win32. |
| `src/export/` | Carga de miniaturas y exportación de anotaciones a PDF/PPTX/PPTM. |
| `integrations/onlyoffice-plugin/` | Plugin de ONLYOFFICE que informa cambios de diapositiva a la aplicación. |
| `tests/` | Pruebas unitarias y prueba de integración headless X11. |

## 3. Flujo de control

```mermaid
flowchart TD
    UI[GTK toolbar] --> CORE[Core / CanvasState]
    CORE --> SESSION[PresentationSession]
    SESSION --> ID[SlideIdentityReconciler]
    SESSION --> EXPORT[PresentationExporter]
    PLATFORM[Platform session + document detector] --> HOST[Host adapters]
    HOST --> SESSION
    HOST --> EVENTS[Slide selection events]
    EVENTS --> SESSION
    IPC[D-Bus / Win32 IPC] --> CORE
    CORE --> RENDER[Cairo renderer]
    RENDER --> OVERLAY[X11 / Win32 overlay]
```

## 4. Estado y sesión

`PresentationSession` mantiene el documento detectado, la página activa, el total de páginas y un mapa de anotaciones indexado por página. Cada `PageAnnotations` contiene geometría de referencia, dimensiones del lienzo, trazos y, cuando el anfitrión lo proporciona, un `slide_id` estable.

Una detección no se considera documento utilizable si no existe una ruta de archivo válida y un formato reconocido. Esto evita asociar trazos o iniciar persistencia sobre un documento que solo se conoce por el título de la ventana.

## 5. Identidad estable de diapositivas

`SlideIdentityReconciler` es una política pura: no conoce DeckCraft, ONLYOFFICE, UNO, ventanas ni lienzos. Recibe la secuencia ordenada de IDs estables entregada por el adaptador y reasigna las anotaciones al nuevo índice.

- Inserción: la anotación permanece con la diapositiva original; la nueva diapositiva no hereda trazos.
- Reordenamiento: la anotación sigue al ID estable.
- Eliminación: se descarta la anotación de la diapositiva eliminada y se conservan las restantes.
- Secuencias incompletas o inválidas: no se debe inferir una identidad que el anfitrión no haya confirmado.

La sesión conserva la responsabilidad de guardar/restaurar el lienzo y de actualizar la selección actual.

## 6. Adaptadores de anfitrión

Los adaptadores aíslan contratos específicos de cada editor. La clasificación común del anfitrión se realiza a partir del título y la clase de ventana, mientras que la obtención de esos metadatos depende de la plataforma.

- DeckCraft: CLI/control local para detectar documento, selección e invocar guardado.
- ONLYOFFICE: plugin para eventos de diapositiva y coordinador nativo para solicitar guardado y comprobar el archivo resultante.
- PowerPoint: automatización COM sobre la instancia/ventana identificada; el backend Win32 expone selección y exportación.
- LibreOffice Impress: se reconoce como anfitrión para acciones de presentación; la sincronización avanzada debe describirse solo hasta donde la implementación y pruebas de esta rama la acrediten.

No se debe asumir que todos los editores ofrecen el mismo nivel de API o confirmación de guardado.

## 7. Matching visual y miniaturas

`ThumbnailLoader` genera miniaturas de las páginas/diapositivas. En Windows puede usar la instancia abierta de PowerPoint mediante COM; existe fallback mediante ONLYOFFICE `x2t`. Linux usa `x2t`. El PDF resultante se rasteriza con `pdftoppm`.

`VisualPageMatcher` compara capturas con miniaturas en escala de grises mediante correlación cruzada normalizada (NCC). El método de búsqueda en captura completa evita depender de una región fija del canvas de ONLYOFFICE.

## 8. Principios de mantenimiento

1. Mantener la política de identidad de diapositivas en el core, no duplicarla en adaptadores.
2. Mantener las APIs y particularidades de cada editor dentro de su adaptador.
3. No iniciar un trazo cuando el documento o la diapositiva activa no estén confirmados.
4. No limpiar anotaciones hasta tener una confirmación de persistencia suficiente para el anfitrión.
5. Tratar el matching visual como mecanismo de identificación, no como sustituto de una identidad estable cuando esta está disponible.
6. Añadir pruebas unitarias a las reglas del core y pruebas de integración para contratos de plataforma.
