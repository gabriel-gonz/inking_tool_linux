# Integraciones con aplicaciones de presentación

## Contrato común

La aplicación identifica el editor anfitrión mediante metadatos de ventana. Los detectores de plataforma obtienen título, clase, geometría y, cuando existe, identificador nativo de ventana. La clasificación común se encuentra en `src/core/presentation_host.hpp`.

Los adaptadores específicos traducen APIs/CLI/eventos del editor a valores neutrales para el core. `PresentationSession` mantiene la selección y las anotaciones; `SlideIdentityReconciler` aplica la política común de identidad.

## PowerPoint (Windows)

El backend Win32 usa COM para interactuar con la instancia de PowerPoint correspondiente a la ventana detectada. La interfaz pública observada incluye:

- Resolver la ruta de la presentación asociada a un HWND.
- Consultar la selección de diapositiva y sus IDs.
- Exportar la presentación abierta a PDF temporal o secuencia PNG.
- Guardar anotaciones en la presentación exacta.

La exportación de miniaturas puede usar la instancia PowerPoint abierta en Windows. Si la detección de ventana/documento o la selección no se confirma, la aplicación debe cancelar el inicio del trazo o el guardado; no debe asociar trazos a una ventana aproximada.

## DeckCraft (Linux)

`DeckCraftAdapter` concentra la detección de PPTX activo, consulta de selección, IDs estables y guardado a través del contrato CLI/control de DeckCraft.

La integración de lanzamiento es opcional:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh
```

El script configura un override de lanzador en el perfil del usuario y usa el puerto loopback 7979. No requiere modificar el lanzador del sistema ni ejecutar el script con sudo. Debe cerrarse completamente DeckCraft y volver a abrirse desde el menú o mediante el PPTX para que la instancia inicie con el servidor de control.

Retirada:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh --remove
```

El adaptador no debe filtrar detalles de CLI al core; devuelve una selección neutral y el core decide la reconciliación.

## ONLYOFFICE Desktop Editors

La integración está compuesta por:

1. Plugin de ONLYOFFICE para recibir el evento de cambio de diapositiva.
2. Puente local de Mint Ink que recibe y procesa los eventos.
3. `OnlyOfficeAdapter` como fachada del plugin y coordinación de guardado.
4. `OnlyOfficeSaveAdapter` para solicitar el atajo de guardado y observar el archivo PPTX.

El adaptador de guardado documenta expresamente una limitación: ONLYOFFICE no ofrece aquí una API local soportada que confirme el estado dirty/clean del documento. El proceso envía el atajo Save y espera a que el archivo sea estable y que `presentation.xml` tenga el número de diapositivas esperado. Esto no equivale a una confirmación explícita del editor.

## LibreOffice Impress

El clasificador común reconoce Impress como anfitrión. Las acciones genéricas de teclado/presentación no implican por sí mismas que exista una API equivalente a los adaptadores de PowerPoint, DeckCraft u ONLYOFFICE. Documentar por separado qué comportamiento se ha probado: detección, selección, sincronización, guardado y reapertura.

## Matriz de capacidades

| Editor | Detección/selección | Identidad estable | Guardado |
|---|---|---|---|
| PowerPoint | COM sobre ventana/documento exactos | IDs de diapositiva expuestos por el backend | Guardado COM |
| DeckCraft | CLI/control local | IDs proporcionados por la selección del host | Guardado por adaptador |
| ONLYOFFICE | Plugin + puente local | IDs/eventos comunicados por plugin | Atajo + estabilidad de archivo y recuento; sin ACK explícito |
| Impress | Clasificación de anfitrión y acciones de plataforma | No asumir sin prueba específica | No asumir sin prueba específica |

## Seguridad y límites

- El puente local debe permanecer ligado a loopback; no exponerlo a interfaces de red.
- Validar mensajes entrantes, origen y formato antes de mutar el estado de sesión.
- El puerto local y la presencia de un proceso editor no constituyen por sí solos autenticación robusta.
- La confirmación de guardado debe ser específica de cada editor; no aplicar una misma heurística a todos.
