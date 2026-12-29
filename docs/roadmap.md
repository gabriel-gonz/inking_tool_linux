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
- Plugin/puente ONLYOFFICE y adaptador CLI DeckCraft, con sincronización y guardado en el editor abierto.
- Aviso de trazos sin guardar.
- Backend COM de PowerPoint.
- Inserción de nueva diapositiva/página según aplicación activa.
- CI Linux/Windows.

## Validado previamente / con límites

- Sincronización de diapositivas en PowerPoint: validada previamente; preservar este comportamiento.
- Reconciliación core: pruebas unitarias de inserción, eliminación y reordenamiento.
- Build y tests: CI Linux y Windows aprobada en `87682d8`.
- Overlay y D-Bus X11: script headless automatizado.

## Regresiones cerradas

- **Issue [#8](https://github.com/gabriel-gonz/inking_tool_linux/issues/8) — ONLYOFFICE y DeckCraft:** los trazos no seguían la diapositiva activa. Corregido en `1898d16` y `061f103`; ver [integraciones](integrations.md#historial-regresión-de-sincronización).

## Limitaciones conocidas

- Wayland nativo no soportado.
- ONLYOFFICE no expone ACK/dirty local. Con el complemento 0.2.0 se confirman las capas en el PPTX; sin él solo se comprueban estabilidad y número de diapositivas.
- ONLYOFFICE plugin instalado en Windows no implica que exista el puente nativo Windows: el adaptador/bridge se compila solo en Linux.
- Exportación OOXML raster PNG; no conserva trazos editables como vectores.
- Sincronización en ONLYOFFICE/DeckCraft sin probar con segundo monitor ni vista del presentador.
- Impress reconocido para acciones generales; paridad de sincronización/guardado no acreditada.
- La licencia no quedó identificada porque no se encontró LICENSE en el árbol revisado.

## Próximos trabajos (diferidos)

1. Validar ONLYOFFICE y DeckCraft en un escritorio Cinnamon real, con varios monitores y con ONLYOFFICE Flatpak (guardado).
2. Endurecer autenticación del puente ONLYOFFICE con nonce de sesión/anti-replay.
3. Investigar una señal más fuerte de confirmación de guardado ONLYOFFICE.
4. Medir liberación COM durante guardado PowerPoint, conservando confirmación y limpieza posterior al éxito.
5. Ampliar fixtures OOXML/PPTM y pruebas round-trip.
6. Evaluar trazos vectoriales editables como etapa futura.
7. Definir si se requiere sincronización/guardado avanzado para Impress.
8. Guardar los trazos en documentos PDF, en la misma posición donde se dibujaron (siguiente versión; ver [backlog](decisions-and-backlog.md#guardado-de-trazos-en-pdf-siguiente-versión)).
