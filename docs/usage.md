# Guía de uso

## Inicio

Ejecuta `mint-ink-toolbar` desde el entorno donde estén disponibles GTK3, Cairo y las dependencias de plataforma. En Linux debe ser una sesión X11/Xorg.

## Herramientas y controles

La barra flotante proporciona controles para anotación, cambio de herramienta, borrado, visibilidad, pizarra y temporizador. La disponibilidad exacta de botones y su estado visual depende del contexto y de la ventana activa.

- **Lápiz / resaltador:** dibuja trazos sobre el overlay.
- **Borrador:** elimina trazos según el comportamiento de la herramienta.
- **Passthrough / interacción:** permite cambiar entre dibujar y dejar pasar la interacción a la aplicación.
- **Pizarra:** cambia el fondo de trabajo.
- **Captura:** exporta un PNG y lo copia al portapapeles.
- **Temporizador:** configura y controla el temporizador de presentación.

Los nombres internos y los métodos D-Bus pueden consultarse en `tests/integration/test_headless_x11.sh`.

## Presentaciones

1. Abre el documento en una aplicación compatible.
2. Comprueba que Mint Ink detecta el documento correcto y su ruta.
3. Inicia la anotación cuando la aplicación confirme la diapositiva activa.
4. Cambia de diapositiva desde el editor y comprueba que los trazos siguen a su diapositiva.
5. Guarda desde Mint Ink cuando la integración de ese editor lo permita.
6. Cierra y vuelve a abrir el documento para verificar la persistencia.

La sincronización de identidad estable se considera validada históricamente en PowerPoint, ONLYOFFICE y DeckCraft. Si aparece una regresión, registrar editor/versión, sistema, secuencia de diapositivas y pasos reproducibles.

## Guardar anotaciones

La exportación PPTX/PPTM inserta imágenes PNG en las diapositivas. No produce objetos vectoriales individuales editables. La confirmación del guardado varía según el editor; consultar [persistencia](persistence.md) e [integraciones](integrations.md).

## DeckCraft

En Linux, configurar el lanzador auxiliar opcional:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh
```

Cerrar completamente DeckCraft y abrirlo de nuevo desde el menú o con doble clic en el PPTX. El canal local de control usa loopback TCP en el puerto 7979.

Para retirar:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh --remove
```

## Capturas

Por defecto, las capturas se guardan en el directorio de imágenes localizado del sistema, dentro de `Mint Ink Toolbar`, y se copian al portapapeles. La opción `ui.export_directory` permite fijar otra carpeta.

## Problemas frecuentes

- **No se detecta el documento:** verifica que el archivo esté guardado en disco y que la ventana corresponda a un anfitrión reconocido.
- **No inicia el trazo:** la selección de diapositiva o la ventana anfitriona puede no haberse confirmado. No fuerces la asignación de trazos.
- **DeckCraft no informa selección:** verifica que se haya iniciado con el servidor de control y que el puerto 7979 de loopback responda.
- **ONLYOFFICE no sincroniza eventos:** verifica que el plugin esté instalado/abierto y que el puente local esté activo.
- **Wayland:** inicia una sesión Xorg; el backend X11 no controla aplicaciones Wayland nativas.
- **Windows no encuentra DLL GTK:** ejecuta desde MSYS2 UCRT64 o instala el runtime empaquetado.

Para reportar un problema, adjunta logs y especifica versiones de Mint Ink, SO, editor, tipo de instalación y pasos exactos.
