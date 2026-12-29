# Requisitos y alcance — v1.3.0

## Objetivo

Proporcionar una barra de anotación flotante sobre el escritorio, con trazos por página/diapositiva, pizarra, temporizador, capturas y exportación de anotaciones en documentos compatibles.

## Estados utilizados

- **Implementado:** existe código en la rama.
- **Validado previamente:** existe evidencia de pruebas funcionales anteriores, pero no implica que siga libre de regresiones.
- **Regresión abierta:** la funcionalidad existe, pero hay un fallo reproducible registrado.
- **Parcial / limitado:** solo se acredita parte de la capacidad.
- **No verificado en esta auditoría:** no se ejecutó en un entorno real durante esta revisión.
- **Diferido:** trabajo futuro, no disponible actualmente.

## Requisitos funcionales

| ID | Requisito | Estado |
|---|---|---|
| RF-01 | Mostrar barra flotante y overlay de anotación. | Implementado |
| RF-02 | Dibujar, resaltar, borrar, usar puntero/láser y alternar interacción. | Implementado |
| RF-03 | Mantener estado del lienzo, deshacer/rehacer y pizarra. | Implementado |
| RF-04 | Proporcionar temporizador de presentación. | Implementado |
| RF-05 | Exportar captura PNG y copiarla al portapapeles. | Implementado; comprobaciones headless presentes |
| RF-06 | Detectar documentos PDF, PPTX y PPTM con ruta utilizable. | Implementado |
| RF-07 | Mantener anotaciones por página/diapositiva. | Implementado |
| RF-08 | Reconciliar trazos mediante IDs estables al insertar, eliminar o reordenar diapositivas. | Core implementado y probado unitariamente; resultado end-to-end por editor varía |
| RF-09 | Sincronizar selección de diapositiva con PowerPoint. | Backend COM implementado; validado previamente |
| RF-10 | Sincronizar selección de diapositiva con ONLYOFFICE. | Implementado (complemento y puente, Linux); probado con ONLYOFFICE 10.0.0 |
| RF-11 | Sincronizar selección de diapositiva con DeckCraft. | Implementado (CLI, Linux); probado con DeckCraft 0.20.0 |
| RF-12 | Reconocer LibreOffice Impress como anfitrión de presentación. | Implementado para clasificación y acciones generales; no implica sincronización/guardado completo |
| RF-13 | Insertar nueva diapositiva o página con atajos según aplicación activa. | Implementado |
| RF-14 | Exportar anotaciones PPTX/PPTM (PDF aplazado a una versión posterior). | Implementado; verificar en editores reales |
| RF-15 | Exponer control externo D-Bus en Linux e IPC Win32. | Implementado |
| RF-16 | Avisar de trazos sin guardar al iniciar o salir de la presentación, al cerrarla y al cerrar Mint Ink. | Implementado; ver límites en `usage.md` y cobertura en `testing.md` |

## Requisitos no funcionales

| ID | Requisito | Evidencia |
|---|---|---|
| RNF-01 | Separar lógica de sesión de APIs específicas de editores. | Core y adaptadores separados |
| RNF-02 | No asociar trazos a un documento sin ruta/formato válidos. | `DetectedDocument::valid` y validación en sesión |
| RNF-03 | No adivinar identidad de páginas cuando el host entrega IDs inválidos o ambiguos. | Validación de secuencias y reconciliador |
| RNF-04 | Evitar sobrescribir el original si falla la instalación del archivo temporal. | Exportador crea temporal, respalda/renombra original y hace rollback |
| RNF-05 | Soportar Linux X11 y Windows Win32. | Backends compilados por plataforma |
| RNF-06 | Automatizar pruebas de core y X11. | GoogleTest y script headless; Windows corre tests unitarios |

## Plataformas

- Linux Mint / Ubuntu en X11/Xorg. La aplicación detecta Wayland y termina mostrando un diálogo.
- Windows 10/11 con MSYS2 UCRT64 para construir.
- No hay backend Wayland nativo.

## Aplicaciones y límites

- PowerPoint: integración COM en Windows.
- ONLYOFFICE: plugin de diapositivas + puente local en loopback en Linux.
- DeckCraft: CLI/control local puerto 7979 en Linux.
- LibreOffice Impress: clasificación como host y atajos generales; no declarar paridad de APIs de selección/guardado.
- WordCraft se reconoce para el atajo de nueva página, no como anfitrión de presentación.

## Fuera de alcance actual

- Trazos Mint Ink como objetos vectoriales individuales editables en PowerPoint.
- Backend Wayland.
- Confirmación nativa de guardado ONLYOFFICE (no hay API soportada disponible para dirty/ack en esta implementación).
- Garantía de funcionamiento con versiones de editor distintas de las probadas; ONLYOFFICE depende de propiedades internas no expuestas por su API.
