# Persistencia y exportación

## Sesión

`PresentationSession` mantiene trazos vectoriales en memoria por página/diapositiva. `PageAnnotations` guarda número, ID estable opcional, geometría de referencia, trazos y marca `touched`. La sesión separa documento activo y anotaciones confirmadas como persistidas.

`mark_annotations_saved` registra los identificadores de los trazos escritos en el archivo y `has_unsaved_annotations` indica si queda alguno nuevo. Al cambiar de documento, `set_document` aparta en memoria la sesión con trazos pendientes (`pending_documents`, `pending_session`, `discard_pending`) y la recupera al volver; la tinta no pasa de un documento a otro. Nada de esto sobrevive al cierre de la aplicación.

## Formatos implementados

- **PPTX/PPTM:** renderizado de trazos a PNG e inserción en el paquete OOXML.
- **PDF:** PDF overlay generado con Cairo y combinado mediante `qpdf`; ver [Posición en PDF](#posición-en-pdf-linux).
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

## Posición en PDF (Linux)

Al empezar cada trazo se captura el monitor. `locate_pdf_pages` busca los bordes laterales de las páginas visibles y compara su contenido con las páginas rasterizadas con `pdftoppm`, así que se admiten scroll, zoom y vista continua. Al guardar, cada trazo se escribe en coordenadas de la hoja (tamaños de `pdfinfo`).

No se guarda nada, y se avisa, si algún trazo no puede ubicarse: página sin sus dos bordes laterales en pantalla, o tramos tan parecidos entre sí que no se distinguen. La tinta en pantalla no se mueve con el scroll. Probado con Xreader en tema claro; otros visores y temas oscuros no están probados.

En Windows se sigue usando la ventana como referencia.

## Guardado en el editor abierto (DeckCraft y ONLYOFFICE)

Con la presentación abierta los trazos no se escriben en el archivo por fuera: se insertan en el editor, que los guarda. Ver [integraciones](integrations.md).

- `plan_ink_layers` agrupa los trazos no guardados por diapositiva y por vista. Cada trazo recuerda el rectángulo de la diapositiva sobre la que se dibujó, así lo hecho en proyección conserva su lugar al volver a edición. Si algún trazo no puede ubicarse, no se inserta ninguno.
- `InkLayerFiles` genera los PNG, incluida la tinta que quede fuera de la diapositiva.
- Las capas se llaman `MintInk_History_…`: el exportador a disco nunca las sustituye. Cada guardado añade capas nuevas.
- `remove_annotations` retira de la pizarra solo lo insertado.

## PowerPoint COM

En Windows hay una ruta de guardado COM para la presentación abierta exacta. La exportación de miniaturas también intenta usar PowerPoint COM antes de recurrir a x2t.

## ONLYOFFICE: garantía limitada

Con el complemento actualizado se confirma que las capas están en el archivo. Sin él, solo se comprueba que el archivo esté estable y el número de diapositivas; eso no demuestra que todos los cambios pendientes se escribieran.

## Limpieza tras guardar

`PresentationSession::clear_saved_annotations` limpia las anotaciones solo cuando el coordinador confirma éxito conforme al contrato del host. No limpiar el canvas antes de una confirmación satisfactoria.

## Guardado desde los avisos

Si el documento está en pantalla se usa el flujo normal del editor. Si se cerró o está apartado, se exporta directamente al archivo (PowerPoint abierto usa COM). En ese caso, si el editor aún lo tiene abierto y guarda después, puede sobrescribir los trazos; el aviso de salida lo advierte.

La exportación directa de PPTX/PPTM al archivo sigue usando el rectángulo de la ventana como referencia: lo dibujado en la vista de edición puede quedar desplazado.

## Riesgos y pruebas necesarias

- PPTX/PPTM con relaciones no convencionales, namespaces, macros, imágenes y formas preexistentes.
- Guardado repetido con y sin cambios; overlays históricos; evitar duplicados.
- Inserción, eliminación y reordenamiento antes/después del guardado.
- Archivo bloqueado, error de temporal, error de rename y rollback.
- Abrir salida en PowerPoint, Impress y ONLYOFFICE.
- DeckCraft y ONLYOFFICE: comprobar posición, limpieza de la pizarra y retirada de lo insertado si falla el guardado.
- ONLYOFFICE: validar de forma independiente el guardado real, no inferirlo de la estabilidad del archivo.
