# Decisiones de arquitectura y backlog

## ADR-001 — Core neutral y adaptadores por editor

**Estado:** Aceptada.

La lógica de sesión e identidad de diapositivas pertenece al core. Cada editor implementa su frontera de integración en un adaptador. La clasificación común del anfitrión evita repetir reglas básicas, mientras que las APIs/transportes permanecen específicos.

**Consecuencias:** una corrección de reconciliación se implementa y prueba una vez; no se replica en DeckCraft, ONLYOFFICE y PowerPoint. Los adaptadores deben entregar datos neutrales y confiables.

## ADR-002 — Identidad estable antes que índices

**Estado:** Aceptada.

Los índices de diapositiva son posiciones mutables. Cuando el anfitrión proporciona IDs estables, la sesión reconcilia las anotaciones con esos IDs después de inserciones, eliminaciones y reordenamientos.

**Consecuencias:** no asignar trazos por coincidencia de índice si hay una secuencia estable disponible. No adivinar IDs ausentes o ambiguos.

## ADR-003 — Anotaciones raster en el paquete OOXML

**Estado:** Aceptada para el alcance actual.

Las anotaciones se insertan como PNG en las diapositivas PPTX/PPTM. La edición vectorial nativa de los trazos queda fuera del alcance actual y puede evaluarse en una etapa futura.

**Consecuencias:** implementación OOXML más acotada y compatibilidad visual; los trazos no se editan como objetos vectoriales individuales de Mint Ink.

## ADR-004 — Confirmación de guardado específica del anfitrión

**Estado:** Aceptada.

Cada editor define su mecanismo de solicitud y confirmación. En ONLYOFFICE, la estabilidad del archivo y el recuento de diapositivas son señales indirectas, no confirmación explícita del editor.

**Consecuencias:** no generalizar la heurística de un editor a otro y no limpiar la sesión antes de la condición de éxito correspondiente.

## Backlog diferido

Los siguientes elementos se documentan como trabajo futuro, no como funcionalidades implementadas:

1. **Endurecimiento del puente local ONLYOFFICE:** evaluar nonce de sesión, validación de origen/CSRF, autenticación de mensajes y controles anti-replay.
2. **Confirmación de guardado ONLYOFFICE:** investigar una señal fiable de que todos los cambios pendientes han sido persistidos; la comprobación actual no demuestra un ACK del editor.
3. **Liberación COM durante guardado PowerPoint:** medir individualmente liberación de `target_slides`, `page_setup`, `slides`, `presentation`, `presentations` y `application`, conservando la espera de confirmación y la limpieza posterior al éxito.
4. **Validación de exportación OOXML:** ampliar fixtures y pruebas de regresión para PPTX/PPTM complejos, relaciones, namespaces y preservación de contenido no Mint Ink.
5. **Trazos editables/vectoriales:** posible segunda etapa; no forma parte del exportador raster actual.

## Funcionalidades validadas que no son backlog

La sincronización de diapositivas mediante identidad estable ya no debe figurar como pendiente genérico de implementación/validación. Se considera funcionalidad validada en PowerPoint, ONLYOFFICE y DeckCraft según el historial de pruebas del proyecto. Solo reabrirla ante una regresión concreta y reproducible.

## Hallazgos de auditoría documental

- La rama es `release/v1.3.0`, pero `CMakeLists.txt` declara versión `1.2.0`; README y scripts de empaquetado reflejan ese valor.
- El README describe correctamente C++20 y backends, pero es demasiado extenso y mezcla guía de usuario, compilación, integración y estructura interna.
- El README del plugin ONLYOFFICE todavía se titula como prototipo de detección y afirma que no existe puente local; el código de esta rama ya incluye `OnlyOfficePluginBridge` y `OnlyOfficeAdapter`. La documentación del plugin necesita alinearse con el código.
- La tabla de capacidades debe distinguir anfitrión reconocido, selección sincronizada y guardado confirmado; no son equivalentes.
- Esta auditoría fue estática: no se ejecutaron builds ni pruebas en esta tarea.
