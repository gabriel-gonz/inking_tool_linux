# Integraciones con editores

## Estado resumido

| Editor | Mecanismo | Estado actual de sincronización de trazos |
|---|---|---|
| PowerPoint (Windows) | Win32 + COM sobre HWND/documento exacto | Validado previamente; no se reporta en #8 |
| ONLYOFFICE | Plugin JavaScript + HTTP loopback en Linux; matching visual auxiliar | Regresión abierta en edición y presentación (#8) |
| DeckCraft | `deckcraft-cli app --port 7979` | Regresión abierta en edición (#8) |
| LibreOffice Impress | Detección por título/clase y atajos generales | Host reconocido; sincronización avanzada/guardado no acreditados |
| WordCraft | Reconocimiento para atajo de nueva página | No es anfitrión de presentación |

## PowerPoint (Windows)

El backend COM resuelve la presentación asociada a la ventana nativa detectada y consulta la selección de diapositiva de esa ventana. La API devuelve número de página e IDs. También exporta la presentación abierta a PDF/PNG para miniaturas y guarda las anotaciones en esa presentación exacta.

Si no se confirma la ventana, documento o selección, el caller no debe asignar trazos. La sincronización PowerPoint se considera previamente validada; la incidencia #8 indica expresamente que no se debe alterar ese comportamiento al corregir ONLYOFFICE/DeckCraft.

## ONLYOFFICE Desktop Editors

### Sincronización de diapositivas

- El plugin escucha `onChangeCurrentSlide`.
- Consulta la secuencia con `Asc.plugin.callCommand`.
- Intenta obtener `GetInternalId()`; usa ID de dibujo o huella de `ToJSON()` como alternativas y, como último recurso, identidad posicional.
- Envía índice base cero e IDs al puente local `127.0.0.1:17643`.
- `OnlyOfficePluginBridge` valida Host/Origin, limita el tamaño de petición y valida índice y secuencia de IDs antes de llamar al handler.
- `PresentationSession` conserva la política de reconciliación.

La documentación del plugin y el instalador muestran que el plugin también se copia en Windows, pero el puente nativo de ONLYOFFICE está excluido de Windows por compilación. No asumir que instalar el plugin en Windows habilita el transporte local.

### Regresión abierta

El issue [#8](https://github.com/gabriel-gonz/inking_tool_linux/issues/8) informa que los trazos no acompañan a la diapositiva ni en modo edición ni en modo presentación. Cambios intentados en el PR #7 (plugin autoritativo en edición, matching visual en presentación y reinicio de estado al cambiar documento) no resolvieron el caso real.

### Guardado

`OnlyOfficeSaveAdapter` envía el atajo Save y espera que el PPTX sea estable y que el recuento de diapositivas de `presentation.xml` coincida con el esperado. No es un ACK nativo: ONLYOFFICE no expone aquí una API local soportada para consultar dirty/clean. Un archivo estable sin cambios puede contener ediciones anteriores si el atajo no llegó al editor. No presentar `success` como prueba de que todos los cambios pendientes se guardaron.

### Seguridad del puente

Escucha solo en loopback IPv4, puerto 17643. Comprueba Host `127.0.0.1:17643` y Origin `file://` (el que envía Desktop Editors) o `null`, tiene límite de 64 KiB y timeout de socket. El token de protocolo estático en el plugin es público, no secreto; la validación de origen y CORS son defensa en profundidad, no autenticación robusta. Nonce de sesión/anti-replay sigue diferido.

## DeckCraft (Linux)

`DeckCraftAdapter` invoca `deckcraft-cli app --port 7979 --method ...` para consultar UI/documento, verificar la ruta activa, leer página/total/IDs y guardar mediante `app.save`. El guardado comprueba que el mismo documento quede con `dirty=false`. Antes del guardado crea una copia del PPTX y, tras confirmar el modelo, restaura overlays gráficos `MintInk_` por identidad de diapositiva, reemplazando los overlays previos para evitar apilarlos.

La integración de lanzador se configura por usuario con:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh --remove
```

El wrapper inicia DeckCraft con `--control 7979`, reutiliza una instancia que ya responda al puerto o advierte si DeckCraft está abierto sin control. No ejecutar el script con sudo.

### Regresión abierta

El issue #8 informa que en modo edición los trazos no acompañan a la diapositiva activa. El PR #7 corrigió el uso explícito del puerto 7979 en las llamadas CLI, pero el reporte posterior indica que la regresión persiste en pruebas reales.

## LibreOffice Impress

`identify_presentation_host` reconoce Impress mediante título o clase de ventana. El README describe atajos generales para iniciar/salir de presentación y crear diapositivas. No se encontró en los adaptadores inspeccionados un contrato comparable a COM, DeckCraft CLI o plugin ONLYOFFICE para consultar secuencia de IDs y confirmar guardado. Tratar cualquier soporte adicional como no verificado hasta que exista prueba concreta.

## Pruebas manuales de integración

No cerrar #8 solo porque CI pase. Reproducir en editores reales:

- ONLYOFFICE: edición, presentación iniciada desde Mint Ink, avance/retroceso, cambio de documento.
- DeckCraft: edición, selección de miniatura, inserción/reordenamiento si aplica.
- Comprobar que el trazo vuelve con su diapositiva, no queda en la siguiente ni desaparece.
- Registrar versión del editor, sistema, modo, secuencia y logs del plugin/CLI.

## Seguimiento durante la presentación

- **ONLYOFFICE:** el complemento escucha `onSlideShowSlideChanged` y `onSlideShowEnd` y marca esos avisos con `show=1`. El reconocimiento visual solo actúa si la versión instalada del complemento no los envía.
- **DeckCraft:** durante la proyección, `document.inspect` conserva la selección del editor; la diapositiva proyectada se lee de `ui.inspect` (`showing.slide`).
- **Identidad en ONLYOFFICE:** se usa el ID interno de la diapositiva, que no cambia al editarla. Antes se usaba su primer objeto o una huella del contenido, y editarla hacía perder los trazos.
- **Latido:** el complemento repite cada segundo su último estado (`hb=1`). La barra solo lo usa si aún no recibió ningún aviso para ese documento, por ejemplo al abrirse después que ONLYOFFICE.
