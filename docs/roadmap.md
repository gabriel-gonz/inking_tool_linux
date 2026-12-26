# Roadmap y estado

Este documento distingue lo que existe de lo que está diferido. No representa un compromiso de calendario.

## Implementado y validado

- Barra flotante y overlay con trazos.
- Core compartido para sesión de presentación y anotaciones por página.
- Reconciliación por identidad estable al insertar, eliminar y reordenar diapositivas.
- Sincronización de diapositivas validada en PowerPoint, ONLYOFFICE y DeckCraft.
- Adaptadores específicos para PowerPoint, DeckCraft y ONLYOFFICE.
- Integración de control externo D-Bus en Linux y Win32 IPC.
- Temporizador, pizarra y exportación de capturas.

## Implementado; validar según entorno

- Exportación PDF/PPTX/PPTM y persistencia raster.
- Compatibilidad de guardado en documentos reales con contenido OOXML diverso.
- Empaquetado DEB y Windows NSIS/portable.
- Pruebas headless X11: el script existe, pero debe ejecutarse en el commit y entorno que se publiquen.

## Diferencias y limitaciones conocidas

- Wayland nativo no está soportado por el backend X11.
- ONLYOFFICE: la implementación espera estabilidad del archivo y coincidencia del número de diapositivas; no recibe confirmación explícita de guardado.
- Los trazos se insertan como PNG, no como objetos vectoriales editables.
- La clasificación de Impress como anfitrión no implica paridad de guardado con otros editores.
- La rama `release/v1.3.0` tiene metadatos de versión CMake/paquetes en 1.2.0.

## Trabajo diferido

1. Medir y optimizar la liberación de objetos COM durante el guardado de PowerPoint: `target_slides`, `page_setup`, `slides`, `presentation`, `presentations` y `application`. Mantener la espera de confirmación y limpiar el lienzo únicamente después del guardado exitoso.
2. Investigar una señal de confirmación de guardado más fuerte para ONLYOFFICE.
3. Endurecer el puente local ONLYOFFICE (validación de mensajes, origen, sesión y protección anti-replay).
4. Ampliar la matriz de fixtures de PPTX/PPTM y pruebas de regresión OOXML.
5. Evaluar trazos vectoriales editables como segunda etapa, fuera del alcance actual.

## No reabrir sin regresión

La sincronización estable de diapositivas no debe mantenerse como pendiente genérico. Reabrir solo si aparece un fallo concreto, reproducible y asociado a un editor/versión.
