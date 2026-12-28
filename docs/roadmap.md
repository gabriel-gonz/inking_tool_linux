# Roadmap — estado de release/v1.3.0

Este roadmap describe el estado observado, no fechas ni compromisos de entrega.

## Implementado

- Aplicación nativa C++20, GTK3, Cairo.
- Backends Linux X11 y Windows Win32.
- Barra flotante, overlay, herramientas de trazo, pizarra, undo/redo y temporizador.
- Captura PNG y portapapeles.
- Sesión de presentación con anotaciones por página.
- Reconciliación de IDs estables en core.
- Exportación PPTX/PPTM. PDF queda para una versión posterior.
- Plugin/puente ONLYOFFICE y adaptador CLI DeckCraft.
- Backend COM de PowerPoint.
- Inserción de nueva diapositiva/página según aplicación activa.
- CI Linux/Windows.

## Validado previamente / con límites

- Sincronización de diapositivas en PowerPoint: validada previamente; preservar este comportamiento.
- Reconciliación core: pruebas unitarias de inserción, eliminación y reordenamiento.
- Build y tests: el PR #7 reportó Linux y Windows build/tests aprobados en su ejecución; el push de merge #13 estaba aún en curso al momento de la revisión (Linux success, Windows in progress).
- Overlay y D-Bus X11: script headless automatizado.

## Regresiones abiertas


- **Issue #8 — ONLYOFFICE:** trazos no acompañan a la diapositiva en edición ni en presentación.
- **Issue #8 — DeckCraft:** trazos no acompañan a la diapositiva en edición.

Las correcciones del PR #7 (plugin autoritativo en edición, matching visual durante presentación, reset de plugin al cambiar documento y puerto explícito 7979) no resolvieron la prueba funcional reportada. La CI headless no reproduce el ciclo real del editor.

## Limitaciones conocidas

- Wayland nativo no soportado.
- ONLYOFFICE no expone ACK/dirty local; el save adapter comprueba estabilidad y slide count.
- ONLYOFFICE plugin instalado en Windows no implica que exista el puente nativo Windows: el adaptador/bridge se compila solo en Linux.
- Exportación OOXML raster PNG; no conserva trazos editables como vectores.
- Impress reconocido para acciones generales; paridad de sincronización/guardado no acreditada.
- La licencia no quedó identificada porque no se encontró LICENSE en el árbol revisado.

## Próximos trabajos (diferidos)

1. Resolver y cerrar #8 tras pruebas reales y tests de regresión.
2. Endurecer autenticación del puente ONLYOFFICE con nonce de sesión/anti-replay.
3. Investigar una señal más fuerte de confirmación de guardado ONLYOFFICE.
4. Medir liberación COM durante guardado PowerPoint, conservando confirmación y limpieza posterior al éxito.
5. Ampliar fixtures OOXML/PPTM y pruebas round-trip.
6. Evaluar trazos vectoriales editables como etapa futura.
7. Definir si se requiere sincronización/guardado avanzado para Impress.
8. Guardar los trazos en documentos PDF, en la misma posición donde se dibujaron (siguiente versión; ver [backlog](decisions-and-backlog.md#guardado-de-trazos-en-pdf-siguiente-versión)).
