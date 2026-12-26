# Persistencia y exportación

## Sesión

`PresentationSession` mantiene trazos vectoriales en memoria por página/diapositiva. `PageAnnotations` guarda número, ID estable opcional, geometría de referencia, trazos y marca `touched`. La sesión separa documento activo y anotaciones confirmadas como persistidas.

`mark_annotations_saved` registra los identificadores de los trazos escritos en el archivo y `has_unsaved_annotations` indica si queda alguno nuevo. Al cambiar de documento, `set_document` aparta en memoria la sesión con trazos pendientes (`pending_documents`, `pending_session`, `discard_pending`) y la recupera al volver; la tinta no pasa de un documento a otro. Nada de esto sobrevive al cierre de la aplicación.

## Formatos implementados

- **PPTX/PPTM:** renderizado de trazos a PNG e inserción en el paquete OOXML.
- **PDF:** PDF overlay generado con Cairo y combinado mediante `qpdf`.
- Otros formatos: no soportados por `PresentationExporter`.

## Flujo PPTX/PPTM

1. C++ genera PNG transparente para cada página tocada.
2. Construye un manifiesto JSON y ejecuta el script Python integrado.
3. El script abre el paquete ZIP/OOXML y resuelve el orden de diapositivas usando `ppt/presentation.xml` y `ppt/_rels/presentation.xml.rels`, no el nombre numérico del archivo slide.
4. Inserta/actualiza imágenes y relaciones de cada diapositiva.
5. Conserva el contenido VBA para PPTM y verifica relaciones de imágenes.
6. Valida que XML/RELS se puedan parsear y que el ZIP no tenga miembros dañados.
7. Escribe a un temporal en el mismo directorio.
8. Sustituye el original solo después de completar el temporal; si la instalación falla, intenta restaurar el original desde respaldo.

La representación persistida es raster PNG. Los trazos no quedan como formas vectoriales individuales editables.

## Idempotencia y conservación

El script distingue los objetos de imagen Mint Ink por nombre y contenido. Las capas de anotación se actualizan/gestionan para evitar duplicados visuales al repetir el guardado. La estrategia exacta de archivo de overlays se implementa en el script Python de `presentation_exporter.cpp`; mantener pruebas de repetición y de preservación de objetos ajenos a Mint Ink.

DeckCraft tiene además un flujo específico: guarda primero mediante el modelo del editor, crea backup previo y después restaura overlays Mint Ink de la copia a las diapositivas del documento guardado usando el ID de diapositiva del paquete. Si no confirma `dirty=false` para el mismo archivo, no ejecuta la restauración de trazos.

## PowerPoint COM

En Windows hay una ruta de guardado COM para la presentación abierta exacta. La exportación de miniaturas también intenta usar PowerPoint COM antes de recurrir a x2t.

## ONLYOFFICE: garantía limitada

El guardado se solicita con el atajo normal del editor. El adaptador espera estabilidad del archivo y coincidencia del número de diapositivas. No recibe confirmación nativa del estado dirty ni del ACK del editor. No afirmar que esta verificación demuestra que todos los cambios pendientes se escribieron.

## Limpieza tras guardar

`PresentationSession::clear_saved_annotations` limpia las anotaciones solo cuando el coordinador confirma éxito conforme al contrato del host. No limpiar el canvas antes de una confirmación satisfactoria.

## Guardado desde los avisos

Si el documento está en pantalla se usa el flujo normal del editor. Si se cerró o está apartado, se exporta directamente al archivo (PowerPoint abierto usa COM). En ese caso, si el editor aún lo tiene abierto y guarda después, puede sobrescribir los trazos; el aviso de salida lo advierte.

## Riesgos y pruebas necesarias

- PPTX/PPTM con relaciones no convencionales, namespaces, macros, imágenes y formas preexistentes.
- Guardado repetido con y sin cambios; overlays históricos; evitar duplicados.
- Inserción, eliminación y reordenamiento antes/después del guardado.
- Archivo bloqueado, error de temporal, error de rename y rollback.
- Abrir salida en PowerPoint, Impress y ONLYOFFICE.
- DeckCraft: comprobar restauración de overlays y dirty=false.
- ONLYOFFICE: validar de forma independiente el guardado real, no inferirlo de la estabilidad del archivo.
