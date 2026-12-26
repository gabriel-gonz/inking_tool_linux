# Requisitos y alcance

## Propósito

Mint Ink Toolbar ofrece herramientas de anotación sobre el escritorio para acompañar presentaciones y documentos. Mantiene trazos por página/diapositiva y proporciona pizarra, temporizador y exportación de capturas.

## Convenciones de estado

- **Implementado:** existe código en la rama auditada.
- **Validado:** además de existir, el proyecto registra validación funcional previa.
- **Parcial:** hay una implementación limitada o dependiente de condiciones concretas.
- **Planificado/diferido:** no forma parte del comportamiento actual.
- **No verificado aquí:** la auditoría estática no ejecutó la funcionalidad.

## Requisitos funcionales

| ID | Requisito | Estado según evidencia |
|---|---|---|
| RF-01 | Mostrar barra flotante de herramientas. | Implementado |
| RF-02 | Dibujar trazos sobre la pantalla mediante overlay. | Implementado |
| RF-03 | Cambiar herramienta, color y fondo del lienzo. | Implementado; D-Bus tiene comprobaciones headless |
| RF-04 | Mantener anotaciones separadas por página/diapositiva. | Implementado |
| RF-05 | Cambiar la página activa y restaurar sus trazos. | Implementado |
| RF-06 | Reconciliar trazos con IDs estables al insertar, borrar o reordenar diapositivas. | Validado en PowerPoint, ONLYOFFICE y DeckCraft según el historial del proyecto; también hay pruebas unitarias |
| RF-07 | Exportar capturas PNG y copiarlas al portapapeles. | Implementado; la integración headless contiene comprobaciones |
| RF-08 | Exportar anotaciones a PDF/PPTX/PPTM. | Implementado; validar por editor y formato |
| RF-09 | Integrarse con PowerPoint mediante COM en Windows. | Implementado |
| RF-10 | Integrarse con DeckCraft mediante CLI/control local. | Implementado |
| RF-11 | Integrarse con ONLYOFFICE mediante plugin y puente local. | Implementado |
| RF-12 | Reconocer LibreOffice Impress como anfitrión. | Implementado para clasificación/acciones genéricas; capacidades avanzadas deben probarse por separado |
| RF-13 | Exponer control externo mediante D-Bus en Linux e IPC Win32. | Implementado |
| RF-14 | Proporcionar temporizador de presentación. | Implementado |

## Requisitos no funcionales

| ID | Requisito | Evidencia / límite |
|---|---|---|
| RNF-01 | Separar la lógica común de las APIs de plataforma. | Core y backends X11/Win32 |
| RNF-02 | Evitar asociar trazos a documentos/ventanas no confirmados. | Validación de documento y consultas de selección |
| RNF-03 | Mantener trazos ligados a identidad de diapositiva, no solo al índice. | `SlideIdentityReconciler` |
| RNF-04 | Evitar duplicar overlays al guardar repetidamente. | Exportador OOXML compara contenido de imagen |
| RNF-05 | Mantener compatibilidad con sistemas objetivo. | Linux X11/Xorg y Windows; Wayland nativo no soportado |
| RNF-06 | Proporcionar pruebas automatizadas del core y de la integración X11. | GoogleTest y script headless |

## Compatibilidad declarada

- Linux Mint / Ubuntu sobre X11/Xorg.
- Windows 10/11 mediante Win32.
- Wayland nativo: no soportado por el backend X11 actual.
- Aplicaciones: PowerPoint (Windows), ONLYOFFICE Desktop Editors, DeckCraft y LibreOffice Impress, con capacidades distintas descritas en [integraciones](integrations.md).

## Fuera de alcance actual

- Trazos Mint Ink guardados como objetos vectoriales individuales editables en PowerPoint.
- Soporte nativo de Wayland.
- Confirmación explícita de guardado de ONLYOFFICE cuando su API no la proporciona al adaptador actual.
- Equiparar la capacidad de guardado de Impress a la de PowerPoint/DeckCraft/ONLYOFFICE sin evidencia.

## Limitaciones y mejoras

Consultar [roadmap](roadmap.md). No convertir mejoras propuestas en compromisos de entrega sin priorización explícita.
