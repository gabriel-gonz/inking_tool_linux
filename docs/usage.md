# Guía de uso

## Inicio

Ejecuta `mint-ink-toolbar` desde una sesión X11/Xorg en Linux o desde el runtime GTK disponible en Windows. En Wayland nativo la aplicación muestra un error y termina.

## Herramientas

La barra flotante ofrece herramientas de anotación (lápiz, resaltador, borrador, puntero/láser), controles de interacción del overlay, colores, pizarra, deshacer/rehacer, captura y temporizador. La interfaz incluye además acciones contextuales de presentación.

- Dibuja con la herramienta activa sobre el overlay.
- Clic derecho en el botón del puntero láser: **Resaltador de cursor**, un halo amarillo que sigue al puntero sin capturar los clics, para seguir usando la aplicación. Se desactiva eligiendo otra herramienta. Solo se muestra en el monitor donde está la barra, no sale en las capturas y en X11 necesita un compositor activo.
- Usa borrador para eliminar trazos y deshacer/rehacer para gestionar cambios.
- Cambia el fondo a pizarra según la necesidad.
- Captura exporta PNG con el escritorio y anotaciones, y copia la imagen al portapapeles.
- El temporizador admite configuración, inicio/pausa y reinicio.

## Documentos y presentaciones

1. Abre un PDF, PPTX o PPTM en una aplicación reconocida.
2. Verifica que Mint Ink haya identificado el archivo guardado y una ruta válida.
3. Dibuja; la sesión almacena trazos por página.
4. Cambia de página desde el editor. La selección debe estar confirmada por el adaptador o por el mecanismo de matching disponible.
5. Guarda mediante la integración compatible (PPTX/PPTM; el guardado en PDF no está disponible en 1.3.0).
6. Reabre el archivo y verifica el resultado.

Al actualizar Mint Ink hay que actualizar también el complemento de ONLYOFFICE y reiniciar el editor. La sincronización en ONLYOFFICE y DeckCraft no se ha probado con un segundo monitor ni con la vista del presentador.

## Modo presentación

El botón de presentación se muestra cuando se detecta un documento PPTX. Clic izquierdo inicia desde el principio; clic derecho intenta iniciar desde la diapositiva actual; durante la proyección, un clic sale con Esc. En ONLYOFFICE se usa Ctrl+F5 y se inicia desde la primera diapositiva, porque el editor no ofrece el mismo atajo para iniciar desde la actual.

La aplicación solo envía estas teclas si la ventana enfocada pertenece a PowerPoint, ONLYOFFICE, Impress o DeckCraft.

## Aviso de trazos sin guardar

Solo aparece si hay trazos nuevos sin guardar en la presentación.

| Situación | Cuándo aparece | Opciones |
|---|---|---|
| Iniciar la presentación desde la barra | Antes de iniciar | Guardar / Continuar sin guardar / Cancelar |
| Iniciarla con el teclado o con el botón del editor | Ya sobre la proyección, visible para el público | Guardar / Continuar sin guardar |
| Salir con Esc o con la barra | Antes de salir | Guardar / Salir sin guardar / Cancelar |
| Salir con un botón o menú del editor, o al acabar las diapositivas | Después de salir | Guardar / Ahora no |
| Cerrar la presentación | Después de cerrarse; se guarda directamente en el archivo | Guardar / Descartar |
| Cerrar Mint Ink | Antes de cerrar, una vez por presentación pendiente | Guardar / Salir sin guardar / Cancelar |

Al salir con «Guardar», primero se abandona la proyección y después se guarda en el editor. Mientras la proyección tiene el foco y hay trazos pendientes, Mint Ink retiene la tecla Esc para poder preguntar.

Al cambiar a otra presentación, los trazos sin guardar se conservan en memoria, se notifica y vuelven al regresar a ella.

Limitaciones:

- El inicio y la salida se detectan porque la proyección ocupa la pantalla completa. Un editor puesto en pantalla completa puede tomarse como una presentación.
- En Windows, solo se reconoce la proyección de PowerPoint.
- Borrar tinta ya guardada no cuenta como pendiente: el exportador conserva las capas anteriores.
- Apagar o cerrar la sesión con Mint Ink abierta no muestra aviso, y los trazos sin guardar se pierden.

## Nueva diapositiva / nueva página

El botón `＋` envía el atajo a la aplicación enfocada. Atajos por aplicación:

| Aplicación | Acción predeterminada |
|---|---|
| DeckCraft | Ctrl+Shift+N |
| WordCraft | Ctrl+Enter (nueva página) |
| Otras (incluye PowerPoint, Impress, Word, Writer y Google Slides/Docs) | Ctrl+M (nueva diapositiva) |

Durante una presentación, la acción puede salir del modo presentación, insertar después de la diapositiva visible y volver a presentar; el comportamiento varía según editor. ONLYOFFICE inicia desde la primera y avanza con AvPág hasta la nueva.

## Guardar

- PPTX/PPTM: las anotaciones se insertan como imágenes PNG.
- PDF: se puede anotar en pantalla, pero 1.3.0 no guarda las anotaciones en el archivo.
- PowerPoint: existe guardado COM directo.
- DeckCraft y ONLYOFFICE: los trazos aparecen como imagen en la presentación abierta y se borran de la pizarra. Desde ahí se mueven o eliminan con el editor.
- ONLYOFFICE no admite cambios mientras proyecta: si guardas durante la presentación, se hará al salir.
- Si el guardado falla, los trazos siguen en la pizarra y no queda nada insertado.
- Mientras se guarda, una ventana «Guardando…» aparece en el centro de la pantalla y la barra queda desactivada.
- ONLYOFFICE necesita el complemento Mint Ink Slide Sync 0.2.0 o posterior. Con uno anterior, los trazos se escriben solo en el archivo.

Consulta [persistencia](persistence.md) e [integraciones](integrations.md).

## Configuración de capturas

La opción `ui.export_directory` permite establecer el directorio de exportación. Si está vacía se usa el directorio de imágenes del usuario. En Linux el script de integración headless prueba una carpeta localizada `Imágenes`; el código resuelve la carpeta mediante APIs/XDG.

## DeckCraft

Tras instalar Mint Ink, configurar el lanzador de usuario:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh
```

Cerrar DeckCraft completamente y volver a abrirlo desde menú o archivo PPTX. El control usa loopback puerto 7979. Para retirar:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh --remove
```

No ejecutar con sudo.

## Diagnóstico

- Documento no detectado: guarda el archivo y comprueba que el editor exponga ruta accesible.
- Trazo cancelado: la ventana/selección no se confirmó; no fuerces una asignación por índice.
- DeckCraft sin respuesta: comprueba que la instancia se inició con servidor de control 7979.
- ONLYOFFICE sin eventos: comprueba plugin Mint Ink Slide Sync, consola del plugin y puerto local 17643.
- Wayland: cambia a Xorg.
- ONLYOFFICE no muestra los trazos guardados: reinícialo para cargar el complemento actualizado.
