# Persistencia y exportación de anotaciones

## Modelo de sesión

Los trazos se almacenan en `PresentationSession`, separados por página/diapositiva. La sesión conserva la identidad del documento, página activa, total de páginas y secuencia de IDs del anfitrión. `PageAnnotations` incluye trazos vectoriales en memoria y geometría de referencia para adaptar el lienzo a cambios de viewport.

La huella del documento (`DocumentFingerprint`) compara ruta, tamaño y fecha de modificación para reconocer cambios observables del archivo.

## Formatos

El exportador declara soporte para PDF, PPTX y PPTM. El formato detectado proviene de la ruta y se conserva junto a la sesión.

## PPTX/PPTM

La ruta de exportación utiliza un script Python embebido invocado por el exportador C++. Este lee el paquete ZIP/OOXML y:

1. Lee `ppt/presentation.xml` y `ppt/_rels/presentation.xml.rels`.
2. Resuelve el orden real de diapositivas mediante las relaciones `r:id`; no presupone que el número de diapositiva coincida con el nombre del archivo XML.
3. Inserta imágenes PNG en las diapositivas correspondientes.
4. Mantiene los elementos VBA y sus declaraciones/relaciones al procesar PPTM.
5. Distingue capas Mint Ink actuales e históricas para conservar anotaciones previas.
6. Usa hashes SHA-256 de imágenes para evitar duplicados de contenido en guardados repetidos.
7. Actualiza relaciones y tipos de contenido del paquete.

La estrategia de representación es raster (PNG). No debe describirse como conservación de trazos editables/vectoriales dentro de PowerPoint.

## Persistencia acumulativa e idempotencia

Las anotaciones históricas Mint Ink se conservan al guardar una nueva capa. Una capa actual anterior se archiva como histórica cuando sus píxeles difieren de la nueva; si son idénticos, se reemplaza sin crear otra capa. Las capas históricas duplicadas se comparan por contenido de imagen.

Una página vacía en la sesión no significa que el usuario haya borrado las anotaciones históricas del archivo: el exportador evita eliminar capas antiguas si no hay un PNG nuevo que las sustituya. La eliminación explícita de trazos y la persistencia de esa intención deben mantenerse diferenciadas de la ausencia de cambios de la sesión.

## PowerPoint

Existe una ruta COM para guardar en la presentación abierta exacta. El backend también puede exportar el documento a PDF/PNG para generar miniaturas. La ruta COM no debe confundirse con la reconstrucción OOXML genérica.

## Confirmación y limpieza

La sesión expone una operación para limpiar anotaciones confirmadas como persistidas. La interfaz debe invocarla solo después de que el coordinador de guardado del editor devuelva éxito conforme al contrato de ese editor. En ONLYOFFICE, el resultado es una comprobación indirecta del archivo, no un ACK del editor.

## Riesgos y pruebas recomendadas

- PPTX/PPTM con relaciones no convencionales, namespaces distintos y contenido VBA.
- Guardados consecutivos sin cambios y con cambios.
- Preservación de formas/imágenes ajenas a Mint Ink.
- Inserción/reordenamiento/eliminación antes de guardar.
- Diapositivas ocultas y presentaciones con relaciones externas.
- Interrupción durante escritura temporal y reemplazo del archivo final.
- Reapertura en PowerPoint, LibreOffice Impress y ONLYOFFICE.
- Verificar que el número y orden de diapositivas no cambien y que no haya duplicación visual.
