# Integraciones con editores

## Estado resumido

| Editor | Mecanismo | Estado actual de sincronización de trazos |
|---|---|---|
| PowerPoint (Windows) | Win32 + COM sobre HWND/documento exacto | Implementado; sincronización validada previamente |
| ONLYOFFICE | Plugin JavaScript + HTTP loopback en Linux; matching visual auxiliar | Implementado; probado con 10.0.0 |
| DeckCraft | `deckcraft-cli app --port 7979` | Implementado; probado con 0.20.0 |
| LibreOffice Impress | Detección por título/clase y atajos generales | Host reconocido; sincronización avanzada/guardado no acreditados |
| WordCraft | Reconocimiento para atajo de nueva página | No es anfitrión de presentación |

## PowerPoint (Windows)

El backend COM resuelve la presentación asociada a la ventana nativa detectada y consulta la selección de diapositiva de esa ventana. La API devuelve número de página e IDs. También exporta la presentación abierta a PDF/PNG para miniaturas y guarda las anotaciones en esa presentación exacta.

Si no se confirma la ventana, documento o selección, el caller no debe asignar trazos. La sincronización PowerPoint se considera validada; no se debe alterar ese comportamiento al corregir otros adaptadores.

### Sondeo

La detección periódica corre en un hilo aparte (`start_host_poll` en `main.cpp`), nunca en el de la interfaz: cada llamada COM espera a PowerPoint, que responde despacio mientras proyecta.

- Hay un solo sondeo a la vez y el siguiente espera al menos lo que tardó el anterior (máximo 2 s).
- Un resultado anterior a un trazo o a un guardado se descarta (`host_sync_generation`).
- La lista de `SlideID` se reutiliza si coinciden el total y la posición de la diapositiva activa (`SlideSequenceCache`, 10 s). Al guardar se relee entera.
- La búsqueda en disco solo se usa si COM no confirma la ruta, y se recuerda 5 s.

Al empezar un trazo la diapositiva sí se confirma en el momento, con la lista en caché.

## ONLYOFFICE Desktop Editors

### Sincronización de diapositivas

- El plugin escucha `onChangeCurrentSlide`.
- Consulta la secuencia con `Asc.plugin.callCommand`.
- Identifica cada diapositiva por su ID interno (una propiedad minificada, localizada por su forma). Si no la encuentra usa `GetInternalId()`, el ID de un dibujo o una huella de `ToJSON()` y, como último recurso, la posición.
- Envía índice base cero e IDs al puente local `127.0.0.1:17643`.
- `OnlyOfficePluginBridge` valida Host/Origin, limita el tamaño de petición y valida índice y secuencia de IDs antes de llamar al handler.
- `PresentationSession` conserva la política de reconciliación.

La documentación del plugin y el instalador muestran que el plugin también se copia en Windows, pero el puente nativo de ONLYOFFICE está excluido de Windows por compilación. No asumir que instalar el plugin en Windows habilita el transporte local.

### Guardado

El complemento (0.2.0 o posterior) inserta los trazos en la presentación abierta y pide guardarla:

1. Mint Ink deja un encargo en el puente, con un PNG por diapositiva y vista. El latido del complemento responde `ink-job` y este lo recoge en `/ink-job`, solo si su `documentTitle` coincide con el archivo.
2. Comprueba que existan todas las diapositivas por ID, inserta con `Api.CreateImage` y `AddObject`, llama a `Api.Save()` e informa en `/ink-result`.
3. Mint Ink confirma en el PPTX que están todas las capas y solo entonces limpia la pizarra. Si no, envía otro encargo que las retira.

ONLYOFFICE aplaza las ediciones mientras proyecta: guardar durante la presentación queda programado y se ejecuta al salir.

Si el complemento es antiguo o no responde, se avisa y se usa `OnlyOfficeSaveAdapter`: envía Ctrl+S, espera un PPTX estable y escribe los trazos en el archivo. En ese caso el editor no los muestra hasta reabrir y la pizarra no se limpia.

### Posición de la diapositiva

La API no expone dónde se dibuja la diapositiva. El complemento la busca por su forma en el objeto `editor` (propiedades minificadas): un rectángulo con la proporción de la diapositiva. Si no lo encuentra o hay dudas no informa posición, y se usa la vía anterior. Revisar al actualizar ONLYOFFICE; comprobado en 10.0.0.

### Seguridad del puente

Escucha solo en loopback IPv4, puerto 17643. Comprueba Host `127.0.0.1:17643` y Origin `file://` (el que envía Desktop Editors) o `null`, tiene límite de 64 KiB y timeout de socket. Los encargos con trazos solo se entregan al origen `file://`. El token de protocolo estático en el plugin es público, no secreto; la validación de origen y CORS son defensa en profundidad, no autenticación robusta. Nonce de sesión/anti-replay sigue diferido.

## DeckCraft (Linux)

`DeckCraftAdapter` invoca `deckcraft-cli app --port 7979 --method ...` para consultar UI/documento, verificar la ruta activa, leer página/total/IDs y guardar mediante `app.save`.

Al guardar, inserta los trazos en la presentación abierta (`slide.go`, `insert.picture`, `shape.rename`), vuelve a la diapositiva del usuario y ejecuta `app.save`. Exige `dirty=false` y que las capas estén en el PPTX; si algo falla retira lo insertado y conserva la pizarra. Funciona también durante la proyección. La posición sale de `slideRect` y `window` en `ui.inspect`. Comprobado en 0.20.0.

La integración de lanzador se configura por usuario con:

```bash
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh
bash /usr/share/mint-ink-toolbar/setup-deckcraft-integration.sh --remove
```

El wrapper inicia DeckCraft con `--control 7979`, reutiliza una instancia que ya responda al puerto o advierte si DeckCraft está abierto sin control. No ejecutar el script con sudo.

## LibreOffice Impress

`identify_presentation_host` reconoce Impress mediante título o clase de ventana. El README describe atajos generales para iniciar/salir de presentación y crear diapositivas. No se encontró en los adaptadores inspeccionados un contrato comparable a COM, DeckCraft CLI o plugin ONLYOFFICE para consultar secuencia de IDs y confirmar guardado. Tratar cualquier soporte adicional como no verificado hasta que exista prueba concreta.

## Historial: regresión de sincronización

[#8](https://github.com/gabriel-gonz/inking_tool_linux/issues/8) se cerró el 26 de diciembre de 2026 (commits `1898d16` y `061f103`):

- **ONLYOFFICE, edición:** el puente rechazaba con 403 el origen `file://` que envía Desktop Editors.
- **ONLYOFFICE, presentación:** se dependía de comparar capturas; ahora se usan los eventos nativos del pase.
- **ONLYOFFICE, trazos perdidos al editar:** la identidad dependía del contenido de la diapositiva.
- **DeckCraft, presentación:** `document.inspect` conservaba la selección del editor.

## Pruebas manuales de integración

La CI no ejercita los editores. Ante cambios en una integración, reproducir en editores reales:

- ONLYOFFICE: edición, presentación iniciada desde Mint Ink, avance/retroceso, cambio de documento.
- DeckCraft: edición, selección de miniatura, inserción/reordenamiento si aplica.
- Comprobar que el trazo vuelve con su diapositiva, no queda en la siguiente ni desaparece.
- Registrar versión del editor, sistema, modo, secuencia y logs del plugin/CLI.

## Seguimiento durante la presentación

- **ONLYOFFICE:** el complemento escucha `onSlideShowSlideChanged` y `onSlideShowEnd` y marca esos avisos con `show=1`. El reconocimiento visual solo actúa si la versión instalada del complemento no los envía.
- **DeckCraft:** durante la proyección, `document.inspect` conserva la selección del editor; la diapositiva proyectada se lee de `ui.inspect` (`showing.slide`).
- **Identidad en ONLYOFFICE:** se usa el ID interno de la diapositiva, que no cambia al editarla. Antes se usaba su primer objeto o una huella del contenido, y editarla hacía perder los trazos.
- **Latido:** el complemento repite su último estado aproximadamente cada segundo, o antes si cambia la posición de la diapositiva (`hb=1`). Si la barra aún no recibió ningún aviso para ese documento, por ejemplo al abrirse después que ONLYOFFICE, lo usa para recuperarlo.
