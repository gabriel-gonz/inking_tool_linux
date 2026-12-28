# Decisiones, hallazgos y backlog

## ADR-001 — Core neutral con adaptadores de host

**Estado:** Aceptada.

La lógica de anotaciones, sesión e identidad se mantiene en `src/core`; los adaptadores encapsulan APIs específicas. Es una separación de tipo Adapter. No se afirma que exista una Factory o Strategy formal para todo el sistema.

**Consecuencia:** una corrección de reconciliación debe vivir en core y no duplicarse en cada editor.

## ADR-002 — Identidad estable sobre índice mutable

**Estado:** Aceptada.

Cuando el editor proporciona IDs válidos, la sesión reconcilia las anotaciones al cambiar el orden de diapositivas. Secuencias inválidas no deben usarse para reasignar trazos.

**Consecuencia:** los tests del core no sustituyen pruebas de entrega real de IDs por los editores.

## ADR-003 — Exportación raster en OOXML

**Estado:** Aceptada para el alcance actual.

PPTX/PPTM recibe imágenes PNG que representan los trazos. La edición vectorial individual queda fuera del alcance actual.

## ADR-004 — Confirmación de guardado específica por editor

**Estado:** Aceptada.

DeckCraft puede comprobar `dirty=false` para el mismo documento. ONLYOFFICE no expone una API local soportada para dirty/ack; el adaptador comprueba estabilidad del archivo y recuento de diapositivas, lo cual es una garantía más débil. PowerPoint usa COM.

## ADR-005 — Preguntar antes de salir reteniendo Esc

**Estado:** Aceptada.

La salida de la proyección la ejecuta el editor, así que solo puede preguntarse antes si Mint Ink recibe la tecla primero. Se retiene Esc únicamente con la proyección enfocada y trazos pendientes; las demás formas de salir se avisan después.

**Consecuencia:** el guardado se ejecuta ya fuera de la proyección, donde todos los adaptadores pueden pedirlo al editor.

## ADR-006 — Insertar los trazos en el editor abierto

**Estado:** Aceptada.

DeckCraft y ONLYOFFICE mantienen el documento en memoria: modificar el PPTX por fuera no se ve y el siguiente guardado del editor puede borrarlo. Como en PowerPoint, los trazos se insertan en el documento abierto y la pizarra se limpia tras confirmarlos en el archivo.

**Consecuencia:** la inserción es todo o nada, y los trazos guardados se borran desde el editor, no con el borrador de Mint Ink.

## Hallazgos de la revisión actual

1. **Versión corregida:** CMake, CPack y scripts de empaquetado declaran/consumen 1.3.0. La documentación previa que decía 1.2.0 estaba desactualizada.
2. **ONLYOFFICE plugin:** README ya describe plugin, puerto 17643, identidades, instalación y límites de seguridad/guardado.
3. **Puente ONLYOFFICE:** loopback IPv4, Host/Origin, tamaño máximo de petición y timeout; token estático no es autenticación robusta.
4. **DeckCraft:** las llamadas usan explícitamente `--port 7979`; el adaptador valida documento activo, inserta los trazos, guarda y espera dirty=false (ADR-006).
5. **Regresión funcional:** el issue [#8](https://github.com/gabriel-gonz/inking_tool_linux/issues/8) sigue abierto. ONLYOFFICE falla al sincronizar trazos en edición y presentación; DeckCraft falla en edición. El PR #7 no resolvió las pruebas reales.
6. **CI:** ejecución #13 del commit de release en progreso al auditar; Linux success, Windows in_progress. Consultar Actions para el resultado final.
7. **Licencia:** no se encontró archivo LICENSE en el árbol auditado; confirmar antes de redistribuir.

## Backlog vigente

1. **Resolver issue #8:** reproducir y corregir sincronización real ONLYOFFICE y DeckCraft, con pruebas de regresión en las aplicaciones instaladas. No alterar el comportamiento validado de PowerPoint.
2. **ONLYOFFICE security hardening:** evaluar nonce de sesión y protección anti-replay; token actual es estático y público, Origin null no autentica.
3. **ONLYOFFICE save acknowledgement:** investigar mecanismo más fiable de confirmación; estabilidad + slide count no prueban que todas las ediciones se hayan guardado.
4. **PowerPoint COM release timing:** medir liberación individual de `target_slides`, `page_setup`, `slides`, `presentation`, `presentations` y `application`. Mantener espera de confirmación y limpiar anotaciones solo después del éxito.
5. **OOXML regression suite:** ampliar fixtures para relaciones/namespaces/macros y round-trip en editores.
6. **Trazos vectoriales editables:** evaluar como segunda etapa, no implementado.
7. **Impress parity:** solo investigar si se prioriza sincronización/guardado nativo comparable; hoy se reconoce como host y soporta acciones generales.

## Guardado de trazos en PDF (siguiente versión)

**Estado:** fuera del alcance de 1.3.0, que bloquea el guardado en PDF (`can_save_annotations`).

**Objetivo:** guardar los trazos en el PDF en la misma posición donde se dibujaron, también con scroll, zoom y vista continua.

**Motivo del aplazamiento:** el exportador tomaba la ventana del visor como si fuera la página, así que los trazos quedaban desplazados y con otra escala.

**Avance:** la rama `feature/pdf-guardado-posicion` (commit `c45cd2f`) localiza la página visible al empezar cada trazo y declara `qpdf` y `poppler-utils` como dependencias del `.deb`.

**Pendiente antes de publicarlo:**

- Probar con la barra en marcha sobre Xreader en modo continuo; hasta ahora se probó con capturas, y la vista con dos páginas parciales fue compuesta.
- Resolver o aceptar el caso de tramos casi idénticos, en el que no se guarda nada y se avisa.
- Probar temas oscuros y otros visores.
- Definir el soporte en Windows, que no incluye este cambio, e incluir `qpdf` en el instalador.
- Al integrar la rama, retirar el bloqueo de 1.3.0 y sus avisos.

## Funcionalidad que no debe volver al backlog sin regresión

La lógica compartida de identidad estable en el core está implementada y tiene tests unitarios. PowerPoint mantiene su validación previa. ONLYOFFICE y DeckCraft sí tienen una regresión concreta abierta y deben permanecer en seguimiento hasta resolver #8.
