# Especificación de Diseño de Software (SDD v1.2) y Backlog Técnico
**Proyecto:** Mint Ink Toolbar (Superposición de Anotación en Pantalla y Cronómetro para Linux Mint X11)  
**Entorno Objetivo:** Linux Mint (Cinnamon, MATE, Xfce) sobre servidor gráfico X11 / Xorg  
**Stack Oficial:** C++20 + CMake/Ninja + GTK3 + Cairo (X11/XRender ARGB 32-bit) + XFixes/XInput2/XRandR/XTest + GDBus (`gio-2.0`) + `nlohmann-json` + `libnotify`

---

## Parte I: Especificación de Diseño de Software (SDD v1.2)

### 1. Resumen y Alcance

* **Objetivo:** Proveer una aplicación de escritorio nativa de superposición (*screen annotation overlay*) y control de tiempos para Linux Mint bajo servidor gráfico X11, inspirada en `PowerPoint Inking Toolbar` de Windows. Permite dibujar a mano alzada, resaltar, señalar con láser virtual, activar pizarra negra/blanca en el propio overlay, navegar diapositivas, anotar directamente sobre cualquier ventana activa y gestionar el tiempo de exposición mediante un cronómetro/temporizador integrado en la barra flotante sin interrumpir la presentación.
* **En alcance (In-Scope):**
  * Ventana transparente sobre el monitor donde reside la barra flotante (*click-through* o captura activa según modo) gestionada mediante extensiones X11 (`XComposite`, `XShape`/`XFixes`, `XInput2`, `XRandR`).
  * Barra de herramientas flotante (*dock* acoplable/arrastrable, rotable `H`/`V` y colapsable con doble clic en el *grip*) con acceso rápido a:
    * **Herramientas de Tinta y Pizarra:** Puntero normal (*pass-through*), Puntero láser virtual (estela con decaimiento), Pluma (trazo sólido), Marcador fluorescente (semitransparente uniforme), Borrador por trazo completo, selector de paleta de colores y grosores, Deshacer/Rehacer (`Ctrl+Z` / `Ctrl+Y`), Limpiar lienzo, Pizarra negra/blanca integrada en el overlay (para dibujar encima sobre cualquier app) y Captura de pantalla anotada (PNG).
    * **Navegación de Presentación:** Botones `Anterior` (`PgUp`) y `Siguiente` (`PgDn`) enviados nativamente mediante `XTest` (`libXtst`) sin dependencias externas como `xdotool`.
    * **Módulo de Cronómetro y Temporizador (*Presentation Timer*):** Display digital integrado en la barra flotante con dos modos: **Cronómetro ascendente** (*Stopwatch*, `00:00:00`) y **Cuenta regresiva** (*Countdown*, configurable directamente desde un *popover* en la barra con presets y duración personalizada), controles de Iniciar/Pausar/Reiniciar, alertas visuales no intrusivas por umbral de tiempo (cambio de color a ámbar al 80% y parpadeo suave en rojo al llegar a `00:00`) y opción de ocultar/mostrar el contador durante la charla.
  * Soporte para entrada por ratón, touch y tabletas digitalizadoras (Wacom/XP-Pen vía `XInput2` con sensibilidad a la presión).
  * Atajos de teclado globales configurables (combinaciones con modificadores vía `XGrabKey`) y atajos locales de lienzo activo (`E`, `Esc`), incluyendo atajos para iniciar/pausar/reiniciar el cronómetro.
  * Instancia única e interfaz IPC local mediante D-Bus de Sesión (`org.mint.InkToolbar`) para automatización o control desde pasadores de diapositivas y *applets* de escritorio.
  * Entregable v1.0: Binario nativo compilado + archivo `.desktop` (el empaquetado `.deb` se difiere a la versión final).
* **Fuera de alcance (Out-of-Scope):**
  * Soporte nativo para sesiones Wayland (el alcance se restringe estrictamente a X11 / Xorg en Linux Mint Cinnamon, MATE y Xfce).
  * Integración directa con los archivos internos (`.odp` o `.pptx`) de LibreOffice Impress para guardar vectores dentro de las diapositivas (las anotaciones existen en una capa visual independiente).
  * Reconocimiento de escritura a mano (OCR) o conversión automática de formas geométricas.
  * Alertas sonoras invasivas por defecto en el temporizador (se priorizan alertas visuales silenciosas para no interrumpir al ponente; el audio queda fuera de esta versión `[SUPUESTO]`).
  * Sincronización en la nube o funciones colaborativas multiusuario en red.

---

### 2. Modelos de Datos y Esquemas

Al ser una aplicación de escritorio nativa en **C++20** (`GTK3` + `Cairo` sobre X11/XRender), las entidades residen en memoria durante la sesión activa y la configuración persiste en `~/.config/mint-ink-toolbar/config.json`.

#### Esquema de Configuración Persistente (`config.json`)

```json
{
  "$schema": "http://json-schema.org/draft-07/schema#",
  "type": "object",
  "required": ["version", "hotkeys", "tools", "timer", "ui"],
  "properties": {
    "version": { "type": "string", "pattern": "^\\d+\\.\\d+\\.\\d+$" },
    "hotkeys": {
      "type": "object",
      "properties": {
        "toggle_overlay": { "type": "string", "default": "Control+Alt+D" },
        "tool_pen": { "type": "string", "default": "Control+P" },
        "tool_highlighter": { "type": "string", "default": "Control+I" },
        "tool_laser": { "type": "string", "default": "Control+L" },
        "tool_eraser": { "type": "string", "default": "Control+E" },
        "clear_canvas": { "type": "string", "default": "E" },
        "undo": { "type": "string", "default": "Control+Z" },
        "redo": { "type": "string", "default": "Control+Y" },
        "timer_toggle_start_pause": { "type": "string", "default": "Control+Alt+T" },
        "timer_reset": { "type": "string", "default": "Control+Alt+R" }
      }
    },
    "tools": {
      "type": "object",
      "properties": {
        "palette": {
          "type": "array",
          "items": { "type": "string", "pattern": "^#[0-9A-Fa-f]{6}$" },
          "minItems": 4,
          "maxItems": 12
        },
        "pen_width_px": { "type": "number", "minimum": 1.0, "maximum": 30.0 },
        "highlighter_width_px": { "type": "number", "minimum": 5.0, "maximum": 60.0 },
        "highlighter_opacity": { "type": "number", "minimum": 0.1, "maximum": 0.8 },
        "pressure_sensitivity": { "type": "boolean", "default": true }
      }
    },
    "timer": {
      "type": "object",
      "properties": {
        "default_mode": { "type": "string", "enum": ["STOPWATCH", "COUNTDOWN"], "default": "STOPWATCH" },
        "default_countdown_sec": { "type": "integer", "minimum": 10, "maximum": 86400, "default": 900 },
        "warning_threshold_pct": { "type": "integer", "minimum": 50, "maximum": 99, "default": 80 },
        "show_overtime": { "type": "boolean", "default": true },
        "visible_in_toolbar": { "type": "boolean", "default": true }
      }
    },
    "ui": {
      "type": "object",
      "properties": {
        "toolbar_position": {
          "type": "object",
          "properties": {
            "x": { "type": "integer", "minimum": 0 },
            "y": { "type": "integer", "minimum": 0 }
          }
        },
        "auto_hide_toolbar": { "type": "boolean", "default": false },
        "orientation": { "type": "string", "enum": ["H", "V"], "default": "H" },
        "collapsed": { "type": "boolean", "default": false },
        "export_directory": { "type": "string", "default": "~/Pictures/Annotations" }
      }
    }
  }
}
```

#### Modelo de Estado en Memoria (Esquema de Dominio C++20)

```typescript
export type ToolType = 'PASSTHROUGH' | 'LASER' | 'PEN' | 'HIGHLIGHTER' | 'ERASER_STROKE';
export type BackdropMode = 'TRANSPARENT' | 'BLACK' | 'WHITE';
export type TimerMode = 'STOPWATCH' | 'COUNTDOWN';
export type TimerStatus = 'IDLE' | 'RUNNING' | 'PAUSED' | 'WARNING' | 'EXPIRED_OVERTIME';

export interface StrokePoint {
  x: number;          // Coordenada X relativa al monitor activo (px)
  y: number;          // Coordenada Y relativa al monitor activo (px)
  pressure: number;   // Rango normalizado [0.0, 1.0] desde XInput2 (default 1.0 para mouse)
  timestampMs: number;// Monotonic clock en milisegundos (para decaimiento del láser)
}

export interface VectorStroke {
  id: string;                 // UUID v4
  tool: 'PEN' | 'HIGHLIGHTER';
  colorHex: string;           // Formato #RRGGBB
  opacity: number;            // 1.0 para PEN, 0.35 por defecto para HIGHLIGHTER
  baseWidthPx: number;
  points: StrokePoint[];
  boundingBox: {
    minX: number;
    minY: number;
    maxX: number;
    maxY: number;
  };
}

export interface TimerState {
  mode: TimerMode;
  status: TimerStatus;
  targetDurationMs: number;             // Aplicable en modo COUNTDOWN (ej. 900000 ms = 15 min)
  accumulatedElapsedMs: number;         // Tiempo acumulado antes de la última pausa
  lastStartMonotonicMs: number | null;  // CLOCK_MONOTONIC al iniciar/reanudar (null si pausado)
  isVisible: boolean;
}

export interface CanvasState {
  activeMonitorId: string;    // Identificador XRandR del monitor donde reside la Ventana Barra (ej. "HDMI-1", "eDP-1")
  activeTool: ToolType;
  backdropMode: BackdropMode; // TRANSPARENT | BLACK | WHITE (vuelve a TRANSPARENT al pasar a PASSTHROUGH)
  selectedColor: string;
  undoStack: VectorStroke[];  // Máximo 200 trazos en historial
  redoStack: VectorStroke[];
  isOverlayInteractive: boolean; // false = XShape input vacío (click-through activo)
  timer: TimerState;
}
```

* **Privacidad / PII:** Ningún dato en `config.json` o memoria contiene PII crítica, excepto la ruta del sistema de archivos en `export_directory` (que puede revelar el nombre de usuario local de Linux). No requiere cifrado en reposo, pero debe respetar permisos estrictos POSIX `0600` para el archivo de configuración y `0700` para el directorio de exportación.

---

### 3. Contratos de Interfaz / API

Servicio **D-Bus de Sesión** (`org.mint.InkToolbar`) para permitir que *applets* de Cinnamon, scripts o botones de presentadores remotos controlen la barra sin simular pulsaciones de teclado.

* **Bus:** Session Bus (`DBUS_SESSION_BUS_ADDRESS`)
* **Nombre del servicio:** `org.mint.InkToolbar`
* **Ruta del objeto:** `/org/mint/InkToolbar/Controller`
* **Interfaz:** `org.mint.InkToolbar.Control1`

#### Métodos Expuestos (Tinta + Cronómetro)

| Método | Firma D-Bus | Parámetros Entrada | Retorno | Descripción |
| :--- | :--- | :--- | :--- | :--- |
| `SetTool` | `(s) -> (b)` | `tool_name: string` (`PASSTHROUGH`, `LASER`, `PEN`, `HIGHLIGHTER`, `ERASER_STROKE`) | `success: boolean` | Cambia la herramienta activa y actualiza la máscara `XShape`. |
| `SetBackdrop` | `(s) -> (b)` | `backdrop: string` (`TRANSPARENT`, `BLACK`, `WHITE`) | `success: boolean` | Cambia el fondo del overlay a transparente, pizarra negra o blanca (sale de `PASSTHROUGH` si es opaco). |
| `SetColor` | `(s) -> (b)` | `hex_color: string` (ej. `"#FF0000"`) | `success: boolean` | Cambia el color activo si cumple el patrón hexadecimal. |
| `ClearCanvas` | `() -> (b)` | Ninguno | `success: boolean` | Vacía `undoStack` y limpia el lienzo actual. |
| `Undo` | `() -> (b)` | Ninguno | `success: boolean` | Revierte el último trazo. Retorna `false` si la pila está vacía. |
| `ExportSnapshot` | `(s) -> (s)` | `file_path: string` (vacío para ruta por defecto) | `saved_path: string` | Captura el escritorio + capa de tinta en PNG y devuelve la ruta absoluta. |
| `TimerStart` | `() -> (b)` | Ninguno | `success: boolean` | Inicia o reanuda el cronómetro/temporizador usando reloj monotónico. |
| `TimerPause` | `() -> (b)` | Ninguno | `success: boolean` | Pausa el conteo actual y consolida `accumulatedElapsedMs`. |
| `TimerReset` | `() -> (b)` | Ninguno | `success: boolean` | Detiene el reloj y reinicia a `00:00` (en `STOPWATCH`) o a `targetDurationMs` (en `COUNTDOWN`). |
| `TimerConfigure` | `(su) -> (b)` | `mode: string` (`STOPWATCH` \| `COUNTDOWN`), `duration_sec: uint32` | `success: boolean` | Configura el modo y duración objetivo (en segundos). |
| `GetTimerState` | `() -> (ssxb)` | Ninguno | `(mode, status, display_ms, is_running)` | Devuelve el estado actual y los milisegundos transcurridos/restantes. |

#### Señales D-Bus Emitidas

* `TimerThresholdReached(s threshold_type, x display_ms)`: Emitida una única vez al cruzar `warning_threshold_pct` (`"WARNING"`) o al llegar a cero en cuenta regresiva (`"EXPIRED"`).

#### Errores D-Bus Estandarizados

* `org.mint.InkToolbar.Error.InvalidArgument` (`400`): Herramienta/modo desconocido, color inválido o `duration_sec` fuera del rango `[10, 86400]`.
* `org.mint.InkToolbar.Error.PermissionDenied` (`403`): Intento de escribir `ExportSnapshot` fuera del directorio `$HOME` del usuario o mediante *path traversal* (`../`).
* `org.mint.InkToolbar.Error.DisplayUnavailable` (`500`): Pérdida de conexión con el servidor X11 o ausencia de compositor activo (`_NET_WM_CM_S<N>`).

---

### 4. Flujo Lógico y Reglas de Negocio

1. **Inicialización, Instancia Única y Verificación de Entorno X11:**
   * Al arrancar, la aplicación consulta `XDG_SESSION_TYPE`. Si el valor es `"wayland"`, aborta limpiamente mostrando un diálogo nativo indicando que el soporte requiere X11.
   * Verifica la propiedad de nombre único en el Session Bus (`org.mint.InkToolbar`). Si ya hay una instancia ejecutándose, le notifica mostrar/alternar la barra y sale limpiamente.
   * Verifica mediante `XGetSelectionOwner` la presencia del átomo `_NET_WM_CM_S<screen>` según `DefaultScreen(display)` (gestor de composición activo, ej. `Muffin` en Cinnamon o `Compton/Picom` en Xfce/MATE) para garantizar soporte de canal alfa RGBA (32-bit visual).
   * Crea dos ventanas independientes con flags `override_redirect = True` (o `_NET_WM_WINDOW_TYPE_DOCK` / `_NET_WM_STATE_ABOVE`):
     * **Ventana Lienzo (*Canvas Overlay*):** Cubre exactamente la geometría del monitor `XRandR` donde está ubicada la Ventana Barra (actualizándose si el usuario arrastra la barra a otro monitor).
     * **Ventana Barra (*Floating Toolbar*):** Ventana compacta flotante (orientación `H`/`V`, colapsable con doble clic en el *grip*) siempre visible sobre el lienzo, conteniendo los botones de tinta, pizarra negra/blanca, navegación de diapositivas y el módulo de cronómetro con popover de duración.

2. **Alternancia entre Modo Dibujo, Pizarra y Modo Pass-Through (`XShape`):**
   * **Regla de Negocio 1 (Click-Through real):** Cuando `activeTool == 'PASSTHROUGH'`, la aplicación fuerza `backdropMode = 'TRANSPARENT'` y aplica una región de entrada vacía (`XFixesCreateRegion` con 0 rectángulos + `XFixesSetWindowShapeRegion(..., ShapeInput, ...)`) sobre la **Ventana Lienzo**, manteniendo visible la tinta ya dibujada pero permitiendo que todos los clics, desplazamientos y eventos de teclado pasen directamente a la ventana subyacente (ej. navegador o LibreOffice).
   * **Regla de Negocio 2 (Interacción con el Cronómetro en Pass-Through):** La **Ventana Barra** conserva su región de entrada activa en todo momento. El usuario puede hacer clic en *Play/Pause/Reset* o configurar la duración del cronómetro, navegar diapositivas (`PgUp`/`PgDn` vía `XTest`) o usar los atajos globales (`Ctrl+Alt+T` / `Ctrl+Alt+R`) sin salir del modo `PASSTHROUGH`.
   * **Regla de Negocio 3 (Captura de Tinta):** Al seleccionar `PEN`, `HIGHLIGHTER`, `LASER` o `ERASER_STROKE` (o activar `BLACK`/`WHITE` backdrop), se restaura la región de entrada de la Ventana Lienzo al área del monitor activo y se captura el puntero mediante eventos `XInput2` orientados a ventana (`XI_ButtonPress`, `XI_Motion`, `XI_ButtonRelease`, `XI_TouchBegin`/`Update`/`End`).

3. **Motor de Tiempo Monotónico y Reglas del Cronómetro:**
   * **Regla de Precisión (Inmunidad a NTP / Cambios de Hora):** El cálculo del tiempo transcurrido **nunca** debe usar el reloj de pared (`CLOCK_REALTIME`), ya que un ajuste automático NTP o cambio de zona horaria corrompería el cronómetro. Debe utilizar exclusivamente `CLOCK_MONOTONIC` (o `CLOCK_BOOTTIME` en Linux).
   * **Cálculo en tiempo real:**
     $$\text{TotalElapsedMs} = \text{accumulatedElapsedMs} + (\text{nowMonotonicMs} - \text{lastStartMonotonicMs})$$
   * **Comportamiento en modo `COUNTDOWN`:**
     * Muestra $\text{RemainingMs} = \text{targetDurationMs} - \text{TotalElapsedMs}$.
     * Cuando $\text{TotalElapsedMs} \ge \text{targetDurationMs} \times (\text{warning\_threshold\_pct} / 100)$, el estado pasa a `WARNING` y el texto del display cambia a color ámbar (`#F59E0B`).
     * Cuando $\text{RemainingMs} \le 0$, el estado pasa a `EXPIRED_OVERTIME`. Si `show_overtime == true`, el reloj continúa contando en negativo con signo `+` en rojo (`+00:01`, `+00:02`...) para que el ponente sepa cuánto tiempo se ha excedido.
   * **Refresco de UI Desacoplado:** El temporizador actualiza la etiqueta de texto en la barra mediante un *timer* de baja frecuencia (`100 ms` / `10 Hz` cuando está `RUNNING`, `0 Hz` cuando está `IDLE`/`PAUSED`), completamente independiente del bucle de renderizado de 60 FPS del lienzo de tinta.

4. **Renderizado, Física del Puntero Láser y Borrador Inteligente:**
   * Los trazos de `PEN` y `HIGHLIGHTER` se rasterizan usando curvas de Bézier cuadráticas suavizadas (interpolación de puntos medios) sobre una superficie **Cairo X11/XRender ARGB 32-bit** con actualización incremental (*damage rects*). Cada trazo de `HIGHLIGHTER` se compone en un grupo temporal (`cairo_push_group` / `cairo_pop_group_to_source` + `cairo_paint_with_alpha`) para garantizar transparencia uniforme sin manchas en las uniones.
   * Cuando `backdropMode` es `BLACK` (`#111111`) o `WHITE` (`#FAFAFA`), el overlay pinta dicho fondo opaco debajo de los trazos, funcionando sobre cualquier aplicación.
   * El modo `LASER` no persiste en `undoStack`. Mantiene un búfer circular de los últimos puntos generados en los últimos `450 ms`, renderizando un núcleo blanco brillante con un halo radial rojo/verde cuyo radio y opacidad decaen linealmente a `0` según `(now - point.timestampMs) / 450`.
   * En `ERASER_STROKE`, al arrastrar el borrador, el sistema calcula la intersección entre el segmento del cursor y el `boundingBox` de cada `VectorStroke` en `undoStack`. Si hay intersección con la polilínea del trazo (distancia menor a `10 px`), el trazo completo se mueve a una operación de borrado reversible mediante `Undo`.

---

### 5. Requisitos No Funcionales: Seguridad (OWASP) y Rendimiento (SLAs)

#### Controles de Seguridad (Adaptados a Aplicaciones de Escritorio Linux / OWASP Desktop)

* **Control de Acceso IPC (BFLA / Autorización Local):** El bus D-Bus `org.mint.InkToolbar` debe registrarse exclusivamente en el *Session Bus* del usuario actual, nunca en el *System Bus*. Ningún proceso ejecutándose bajo otro `UID` podrá invocar métodos ni leer señales.
* **Validación y Sanitización de Entradas (Path Traversal e Integer Overflow):**
  * El método `ExportSnapshot(file_path)` debe canonicalizar la ruta destino (`realpath`) y verificar estrictamente que comience con el prefijo `$HOME` del usuario actual. Cualquier ruta que apunte a `/etc`, `/tmp` compartido o contenga secuencias no resueltas será rechazada.
  * `TimerConfigure` valida estrictamente que `duration_sec` esté en `[10, 86400]` (máximo 24 horas) para evitar desbordamientos en el cálculo de milisegundos (`uint64`).
* **Protección de Memoria y Anti-DoS Local:** Limitar el número máximo de puntos por trazo individual a `10,000` puntos y el historial `undoStack` a `200` trazos para prevenir agotamiento de memoria RAM/VRAM durante sesiones largas.
* **Integridad de Atajos Globales vs Locales:** Al usar `XGrabKey`, la aplicación debe capturar únicamente combinaciones con modificadores registradas en `config.json` (considerando `NumLock`/`CapsLock` y manejando `BadAccess`) y liberar todos los *grabs* (`XUngrabKey`) inmediatamente si la aplicación entra en estado de pausa, bloqueo de sesión o cierre, evitando secuestrar el teclado. Los atajos sin modificadores (`E`, `Esc`) solo actúan como atajos locales cuando la Ventana Lienzo está en modo dibujo/pizarra activa, nunca como `XGrabKey` global.

#### SLAs y Métricas de Rendimiento

* **Latencia de Tinta (*Input-to-Frame-Submit / Motion-to-Photon SW*):**
  * `p50`: **<= 8 ms** (desde recepción `XInput2` hasta `cairo_surface_flush`/`XFlush`).
  * `p95`: **<= 14 ms**.
  * `p99`: **<= 16.6 ms** (garantizando 60 FPS estables sin *tearing* ni retraso perceptible respecto al cursor).
* **Deriva del Cronómetro (*Clock Drift*):** **<= 5 ms por hora** de ejecución continua gracias al uso de `CLOCK_MONOTONIC` (sin acumulación de error por *timers* de UI).
* **Consumo de Recursos en Reposo (`PASSTHROUGH` + Cronómetro `RUNNING`):**
  * Uso de CPU: **< 0.8%** de un núcleo (redibujado parcial únicamente del rectángulo del reloj en la barra cada `100 ms`, sin redibujar la Ventana Lienzo; **< 0.5%** si el cronómetro está pausado).
  * Huella de memoria RAM: **<= 48 MB** RSS con 50 trazos activos en pantalla.
* **Tiempo de Arranque (*Cold Start*):** **<= 250 ms** desde la ejecución del binario hasta que la barra flotante es visible e interactiva.

---

### 6. Casos Borde y Manejo de Errores

| Escenario Límite | Causa Técnica en X11 / Linux Mint | Comportamiento Esperado del Sistema |
| :--- | :--- | :--- |
| **Compositor desactivado o reiniciado** | El usuario desactiva los efectos visuales en Xfce/MATE o `Muffin` se reinicia (`Alt+F2` -> `r`). | La aplicación escucha la señal de cambio de propietario de `_NET_WM_CM_S<N>`. Mientras no haya compositor, cambia el fondo del lienzo a modo *Snapshot Estático* (congela una captura de pantalla de fondo para dibujar encima) y restaura la transparencia real en cuanto el compositor vuelve; la barra flotante y el cronómetro siguen operando normalmente. |
| **Ajuste de hora del sistema (NTP) durante la charla** | El demonio `systemd-timesyncd` adelanta o atrasa el reloj del sistema mientras el cronómetro corre. | Al emplear `CLOCK_MONOTONIC`, el cronómetro ignora por completo los saltos en el reloj de pared y mantiene la cuenta exacta sin saltos ni valores negativos erróneos. |
| **Suspensión o hibernación del portátil con cronómetro activo** | El usuario cierra la tapa del portátil con el cronómetro en estado `RUNNING`. | `CLOCK_MONOTONIC` se detiene durante la suspensión del kernel; al reanudar, el cronómetro continúa exactamente desde el segundo en que se suspendió sin sumar el tiempo que el equipo estuvo dormido `[SUPUESTO: comportamiento deseado para pausas de equipo]`. |
| **Conexión/Desconexión de Monitor Externo o cambio de monitor de la barra** | Cambio de resolución/topología vía `XRandR` o arrastre de la `Ventana Barra` hacia otro monitor. | Suscripción a eventos `RRScreenChangeNotify` y evento de fin de arrastre de la barra. Recalcula el monitor `XRandR` que contiene a la barra, ajusta la `Ventana Lienzo` a dicho monitor y escala proporcionalmente las coordenadas de `undoStack` si cambia la resolución. |
| **Pantalla Bloqueada (`cinnamon-screensaver` / `mate-screensaver` / `light-locker`)** | El usuario bloquea la sesión mientras tiene el modo `PEN` activo (con *pointer grab* activo). | Al detectar el evento de bloqueo vía D-Bus (`org.cinnamon.ScreenSaver`, `org.mate.ScreenSaver`, `org.freedesktop.ScreenSaver` o `org.freedesktop.login1`), la aplicación cambia automáticamente a `PASSTHROUGH` (limpiando cualquier pizarra negra/blanca) y libera *grabs* en `< 50 ms` para no bloquear el campo de contraseña. El cronómetro sigue corriendo en segundo plano si estaba activo. |
| **Archivo `config.json` corrupto o con permisos inválidos** | Edición manual errónea del JSON por parte del usuario. | Respalda el archivo corrupto como `config.json.bak`, carga la configuración por defecto en memoria, regenera un `config.json` válido y muestra una notificación no intrusiva (`libnotify`). |
| **Tableta digitalizadora desconectada en caliente** | Desconexión USB de tableta Wacom durante un trazo activo. | `XInput2` emite `XIDeviceChanged`. El motor cierra el trazo actual limpiamente (`mouseup` sintético) y vuelve al dispositivo *Virtual Core Pointer* sin perder los trazos previos. |
| **Captura de pantalla (`ExportSnapshot`) con cronómetro visible** | El usuario exporta una captura mientras el temporizador está en pantalla. | Por defecto, la captura incluye el escritorio y los trazos del lienzo, excluyendo la Ventana Barra (y el cronómetro) para mantener limpia la imagen exportada `[SUPUESTO]`. |

---

### 7. Criterios de Aceptación (Gherkin)

```gherkin
Característica: Anotación en pantalla y cronómetro de presentación sobre X11

  Antecedentes:
    Dado que el usuario ejecuta la aplicación en Linux Mint bajo una sesión "x11"
    Y el gestor de composición X11 (_NET_WM_CM_S0) está activo

  Escenario: Dibujar a mano alzada con pluma y cambiar a modo pass-through
    Dado que la herramienta activa es "PEN" con color "#FF0000"
    Cuando el usuario arrastra el cursor desde (100, 100) hasta (300, 300)
    Entonces se renderiza un trazo rojo continuo en menos de 16 ms
    Y el trazo se almacena en la pila de historial (undoStack)
    Cuando el usuario selecciona la herramienta "PASSTHROUGH" en la barra flotante
    Entonces la Ventana Lienzo aplica una región de entrada vacía mediante XFixes
    Y el trazo rojo permanece visible sobre el escritorio
    Y un clic en la coordenada (200, 200) interactúa directamente con la ventana subyacente

  Escenario: Decaimiento automático del puntero láser virtual
    Dado que la herramienta activa es "LASER"
    Cuando el usuario mueve el cursor generando puntos en el lienzo
    Entonces se dibuja una estela luminosa siguiendo el cursor
    Y después de transcurridos 450 ms desde el último movimiento
    Entonces la estela desaparece por completo sin dejar elementos en el historial (undoStack)

  Escenario: Operación de cuenta regresiva con alertas visuales y tiempo extra
    Dado que el cronómetro está configurado en modo "COUNTDOWN" con duración de 100 segundos
    Y el umbral de advertencia está configurado en 80%
    Cuando el usuario inicia el temporizador mediante el atajo "Control+Alt+T"
    Y transcurren 80 segundos monotónicos
    Entonces el estado del temporizador cambia a "WARNING"
    Y el indicador visual en la barra cambia a color ámbar
    Cuando transcurren 25 segundos adicionales (total 105 segundos)
    Entonces el estado cambia a "EXPIRED_OVERTIME"
    Y el display muestra "+00:05" en color rojo sin bloquear la interacción con el escritorio

  Escenario: Control del cronómetro en modo Pass-Through sin perder el foco
    Dado que la aplicación está en modo "PASSTHROUGH" sobre una presentación en LibreOffice Impress
    Y el cronómetro está en estado "RUNNING"
    Cuando el usuario hace clic en el botón "Pausar" del cronómetro en la barra flotante
    Entonces el cronómetro pasa a estado "PAUSED" congelando el tiempo transcurrido
    Y el modo de lienzo permanece en "PASSTHROUGH"

  Escenario: Prevención de bloqueo de sesión ante salvapantallas
    Dado que la herramienta activa es "HIGHLIGHTER" con captura de entrada activa
    Cuando el entorno de escritorio emite la señal D-Bus de bloqueo de pantalla
    Entonces la aplicación cambia automáticamente al modo "PASSTHROUGH" en menos de 50 ms
    Y libera cualquier captura exclusiva de teclado o puntero en X11

  Escenario: Bloqueo de Path Traversal al exportar captura anotada
    Dado que existen anotaciones visibles en el lienzo
    Cuando un cliente local invoca el método D-Bus "ExportSnapshot" con la ruta "/etc/cron.d/malicious.png"
    Entonces el servicio rechaza la operación devolviendo el error "org.mint.InkToolbar.Error.PermissionDenied"
    Y no se escribe ningún archivo fuera del directorio "$HOME" del usuario

  Escenario: Validación de límites en configuración del temporizador vía D-Bus
    Dado que el servicio D-Bus "org.mint.InkToolbar" está activo
    Cuando un cliente invoca "TimerConfigure" con modo "COUNTDOWN" y duración 0 segundos
    Entonces el servicio rechaza la petición con el error "org.mint.InkToolbar.Error.InvalidArgument"
    Y el estado actual del temporizador no se modifica
```

---
---

## Parte II: Plan de Implementación y Backlog Técnico

### 1. Mapa de Dependencias y Orden de Ejecución

* **Fase 1: Cimientos, Modelos y Capa X11 Base (Paralelizable parcialmente)**
  * `TICKET-01` (Modelos de estado y gestor de `config.json`) y `TICKET-02` (Verificación de entorno X11, compositor `_NET_WM_CM_S0` y ventanas base) arrancan sin bloqueos.
  * `TICKET-03` (Máscara `XShape` para *click-through* y captura `XInput2`) depende de las ventanas creadas en `TICKET-02`.
* **Fase 2: Motores Core de Tinta y Cronómetro (Desarrollo en paralelo)**
  * `TICKET-04` (Motor de renderizado Cairo/Skia, curvas Bézier y puntero láser con decaimiento) y `TICKET-05` (Borrador inteligente `ERASER_STROKE` e historial Undo/Redo) dependen de `TICKET-01` y `TICKET-03`.
  * `TICKET-06` (Motor de cronómetro/temporizador monotónico con umbrales) depende únicamente de `TICKET-01` y puede desarrollarse en paralelo con el motor de tinta.
* **Fase 3: Interfaz de Usuario, IPC D-Bus y Atajos Globales**
  * `TICKET-07` (Barra flotante UI con controles de tinta y widget de cronómetro) integra los motores de `TICKET-04`, `TICKET-05` y `TICKET-06`.
  * `TICKET-08` (Servicio D-Bus `org.mint.InkToolbar` y exportación segura `ExportSnapshot`) y `TICKET-09` (Atajos globales `XGrabKey` y resiliencia ante salvapantallas/XRandR) cierran la integración del sistema.
* **Fase 4: Aseguramiento de Calidad y Seguridad**
  * `TICKET-10` (Suite automatizada de pruebas unitarias, integración D-Bus y verificación de SLAs).

---

### 2. Resumen Ejecutivo del Backlog

| ID | Título del Ticket | Tipo | Área | Estimación | Bloqueado por |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TICKET-01` | Modelos de estado en memoria y gestor resiliente de `config.json` | `Task` | `Core` | `S` (1d) | Ninguno |
| `TICKET-02` | Inicialización de ventanas X11 transparentes y detección de compositor | `Task` | `X11/Windowing` | `M` (2d) | Ninguno |
| `TICKET-03` | Implementación de modo Pass-Through (`XFixes`/`XShape`) y captura `XInput2` | `Task` | `X11/Input` | `M` (2d) | `TICKET-02` |
| `TICKET-04` | Motor de renderizado vectorial (Pluma, Marcador y Láser con decaimiento) | `Task` | `Graphics` | `L` (3d) | `TICKET-01`, `TICKET-03` |
| `TICKET-05` | Borrador inteligente por intersección (`ERASER_STROKE`) e historial Undo/Redo | `Task` | `Core` | `M` (2d) | `TICKET-01`, `TICKET-04` |
| `TICKET-06` | Motor de cronómetro y cuenta regresiva basado en `CLOCK_MONOTONIC` | `Task` | `Core` | `M` (2d) | `TICKET-01` |
| `TICKET-07` | Barra flotante UI (*Floating Toolbar*) con paleta y display de tiempo | `Task` | `Frontend/UI` | `L` (3d) | `TICKET-02`, `TICKET-05`, `TICKET-06` |
| `TICKET-08` | Servidor IPC D-Bus (`org.mint.InkToolbar`) y exportación segura PNG | `Security` | `IPC/Backend` | `M` (2d) | `TICKET-05`, `TICKET-06` |
| `TICKET-09` | Atajos globales (`XGrabKey`), multi-monitor (`XRandR`) y liberación ante bloqueo | `Security` | `X11/System` | `M` (2d) | `TICKET-03`, `TICKET-07` |
| `TICKET-10` | Suite de pruebas automatizadas (Gherkin, D-Bus, reloj monotónico y SLAs) | `Test` | `QA` | `M` (2d) | `TICKET-08`, `TICKET-09` |

---

### 3. Detalle de Tickets

#### `[TICKET-01]` Modelos de estado en memoria y gestor resiliente de `config.json`

* **Etiquetas:** `core`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Implementar las estructuras de datos en memoria (`CanvasState`, `VectorStroke`, `StrokePoint`, `TimerState`) y el cargador/serializador de `~/.config/mint-ink-toolbar/config.json` validando el esquema JSON v1.1. Garantizar permisos POSIX estrictos (`0600` para el archivo de configuración y `0700` para directorios) y recuperación automática ante archivos corruptos.
* **Checklist de implementación:**
  - [ ] Definir estructuras tipadas para `ToolType`, `TimerMode`, `TimerStatus`, `VectorStroke` (con `boundingBox`) y `TimerState`.
  - [ ] Implementar validación de esquema JSON para `hotkeys`, `tools`, `timer` y `ui` con valores por defecto.
  - [ ] Aplicar permisos POSIX `0600` al crear o escribir `config.json`.
  - [ ] Implementar respaldo automático (`config.json.bak`) y regeneración limpia si el JSON está corrupto al iniciar.
* **Criterios de Aceptación (Definition of Done):**
  - Si `config.json` contiene sintaxis inválida, la aplicación respalda el archivo como `config.json.bak`, carga la configuración por defecto sin *crash* y emite una notificación `libnotify`.
  - El archivo generado en `~/.config/mint-ink-toolbar/config.json` tiene permisos exactos `-rw-------` (`0600`).

---

#### `[TICKET-02]` Inicialización de ventanas X11 transparentes y detección de compositor

* **Etiquetas:** `x11-windowing`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Crear el subsistema de gestión de ventanas X11 que valida `XDG_SESSION_TYPE == "x11"`, verifica la presencia del compositor `_NET_WM_CM_S<screen>` para soporte RGBA de 32 bits e instancia las dos ventanas independientes (`Ventana Lienzo` ajustada al monitor donde reside la barra según `XRandR` y `Ventana Barra` flotante con `override_redirect` / `_NET_WM_STATE_ABOVE`).
* **Checklist de implementación:**
  - [ ] Validar `XDG_SESSION_TYPE` al arranque; abortar con diálogo nativo informativo si es `"wayland"`.
  - [ ] Consultar propietario de `_NET_WM_CM_S<screen>` mediante `XGetSelectionOwner` y solicitar visual ARGB de 32 bits.
  - [ ] Instanciar `Ventana Lienzo` ajustada a los límites del monitor activo y `Ventana Barra` siempre visible encima.
  - [ ] Implementar modo *fallback* (*Snapshot Estático* del escritorio) si el compositor se desactiva o reinicia en caliente (`Alt+F2` -> `r`).
* **Criterios de Aceptación (Definition of Done):**
  - El arranque (*Cold Start*) hasta mostrar ambas ventanas transparentes toma `<= 250 ms`.
  - Si el gestor de composición se detiene durante la sesión, la aplicación conmuta a *Snapshot Estático* sin cerrar la sesión y restaura la transparencia al volver `_NET_WM_CM_S0`.

---

#### `[TICKET-03]` Implementación de modo Pass-Through (`XFixes`/`XShape`) y captura `XInput2`

* **Etiquetas:** `x11-input`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Implementar el cambio dinámico de región de entrada mediante `XFixesCreateRegion` y `XFixesSetWindowShapeRegion(..., ShapeInput, ...)` sobre la `Ventana Lienzo`, junto con la suscripción a eventos `XInput2` orientados a ventana (`XI_ButtonPress`, `XI_Motion`, `XI_ButtonRelease`, `XI_Touch*`) para capturar coordenadas sub-píxel y presión normalizada `[0.0, 1.0]` de tabletas digitalizadoras.
* **Checklist de implementación:**
  - [ ] Implementar función `set_overlay_interactive(bool)`: aplicar región de entrada vacía (0 rectángulos) cuando `activeTool == 'PASSTHROUGH'` y restaurar región completa en modos de dibujo.
  - [ ] Mantener la región de entrada de la `Ventana Barra` siempre activa independientemente del modo del lienzo.
  - [ ] Suscribir dispositivos `XInput2` para extraer `(x, y, pressure)` y manejar desconexiones en caliente (`XIDeviceChanged`) cerrando el trazo activo limpiamente.
* **Criterios de Aceptación (Definition of Done):**
  - En modo `PASSTHROUGH`, un clic en `(200, 200)` sobre el lienzo con trazos visibles interactúa directamente con la ventana subyacente, mientras que los botones de la `Ventana Barra` siguen respondiendo al clic.

---

#### `[TICKET-04]` Motor de renderizado vectorial (Pluma, Marcador y Láser con decaimiento)

* **Etiquetas:** `graphics`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Desarrollar el pipeline de renderizado 2D con Cairo sobre X11/XRender ARGB 32-bit para dibujar trazos suavizados mediante curvas de Bézier cuadráticas (`PEN` opaco y `HIGHLIGHTER` en grupo temporal para opacidad uniforme `0.1–0.8`), pizarra negra/blanca en el propio overlay (`BackdropMode`) y el puntero `LASER` con búfer circular de `450 ms` y decaimiento lineal sin persistencia en historial.
* **Checklist de implementación:**
  - [ ] Implementar interpolación de puntos medios con curvas de Bézier cuadráticas aplicando grosor dinámico según `pressure` (si `pressure_sensitivity == true`).
  - [ ] Implementar búfer circular para `LASER` que descarte puntos con `(now - timestampMs) > 450 ms` y renderice núcleo blanco + halo radial con opacidad decreciente.
  - [ ] Optimizar bucle de redibujado (*damage rects*) para consumir `0%` de CPU cuando `activeTool == 'PASSTHROUGH'` y no hay láser activo.
* **Criterios de Aceptación (Definition of Done):**
  - Latencia de tinta (*Motion-to-Photon*): `p50 <= 8 ms`, `p95 <= 14 ms`, `p99 <= 16.6 ms`.
  - Tras detener el puntero `LASER` durante `450 ms`, la estela desaparece completamente y `undoStack.length` permanece sin cambios.

---

#### `[TICKET-05]` Borrador inteligente por intersección (`ERASER_STROKE`) e historial Undo/Redo

* **Etiquetas:** `core`, `media-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Implementar la lógica geométrica del borrador por trazo completo (`ERASER_STROKE`) y la gestión de pilas `undoStack` y `redoStack` con límites duros de memoria anti-DoS (`200` trazos máximo en historial y `10,000` puntos máximo por trazo).
* **Checklist de implementación:**
  - [ ] Implementar filtro rápido por `boundingBox` seguido de cálculo de distancia segmento-polilínea (`< 10 px`) para detectar trazos interceptados por el borrador.
  - [ ] Registrar las eliminaciones del borrador y acciones de `ClearCanvas` como operaciones reversibles en `undoStack`.
  - [ ] Aplicar límites estrictos: truncar/cerrar trazo al alcanzar `10,000` puntos y descartar el elemento más antiguo de `undoStack` al superar `200` trazos.
* **Criterios de Aceptación (Definition of Done):**
  - Al pasar el borrador a menos de `10 px` de un trazo existente, este desaparece de inmediato y se restaura íntegro al ejecutar `Undo`.
  - Con `50` trazos complejos en pantalla, el consumo RSS de memoria total no supera los `48 MB`.

---

#### `[TICKET-06]` Motor de cronómetro y cuenta regresiva basado en `CLOCK_MONOTONIC`

* **Etiquetas:** `core`, `timer`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Construir el módulo de cronómetro ascendente (`STOPWATCH`) y cuenta regresiva (`COUNTDOWN`) desacoplado del bucle de 60 FPS del lienzo. Debe usar exclusivamente `CLOCK_MONOTONIC` para ser inmune a saltos NTP y gestionar transiciones de estado (`IDLE`, `RUNNING`, `PAUSED`, `WARNING`, `EXPIRED_OVERTIME`).
* **Checklist de implementación:**
  - [ ] Implementar máquina de estados `TimerState` usando `clock_gettime(CLOCK_MONOTONIC)` para calcular `TotalElapsedMs`.
  - [ ] Implementar transición automática a `WARNING` al alcanzar `warning_threshold_pct` (por defecto `80%`) y a `EXPIRED_OVERTIME` al cruzar `0 ms` en `COUNTDOWN` (mostrando tiempo extra `+MM:SS` si `show_overtime == true`).
  - [ ] Configurar *timer* de UI desacoplado a `10 Hz` (`100 ms`) solo cuando `status` está activo, deteniéndose (`0 Hz`) en `IDLE`/`PAUSED`.
* **Criterios de Aceptación (Definition of Done):**
  - Deriva máxima verificada `<= 5 ms` por hora de ejecución continua y cero saltos ante cambios manuales del reloj del sistema (`date -s`).
  - Dado un temporizador `COUNTDOWN` de `100 s` con umbral al `80%`, cambia a `WARNING` a los `80 s` y a `EXPIRED_OVERTIME` mostrando `+00:05` a los `105 s`.

---

#### `[TICKET-07]` Barra flotante UI (*Floating Toolbar*) con paleta y display de tiempo

* **Etiquetas:** `frontend-ui`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Construir la interfaz gráfica GTK3 de la `Ventana Barra` flotante, arrastrable, rotable (`H`/`V`) y colapsable con botones para `PASSTHROUGH`, `LASER`, `PEN`, `HIGHLIGHTER`, `ERASER_STROKE`, selector de paleta de colores, grosores, `Undo`/`Redo`, `Clear`, `Pizarra Negra`/`Blanca`, `Anterior`/`Siguiente` diapositiva (`XTest`), `Snapshot` y el display digital del cronómetro/temporizador con *Play/Pause/Reset*, cambio de modo y *popover* para editar la duración del `COUNTDOWN`.
* **Checklist de implementación:**
  - [ ] Maquetar barra compacta arrastrable con estado visual activo claro para la herramienta y color seleccionados.
  - [ ] Integrar el módulo visual del cronómetro con cambio de color dinámico: neutro (`RUNNING`), ámbar `#F59E0B` (`WARNING`) y rojo parpadeante suave (`EXPIRED_OVERTIME`), además de botón para ocultar/mostrar el contador.
  - [ ] Asegurar redibujado parcial exclusivo del rectángulo del reloj cada `100 ms` sin invalidar la `Ventana Lienzo`.
* **Criterios de Aceptación (Definition of Done):**
  - Estando en modo `PASSTHROUGH` sobre LibreOffice Impress, el usuario puede pulsar *Pausar* en el cronómetro de la barra flotante sin perder el modo *pass-through*.
  - Con el cronómetro `RUNNING` en modo `PASSTHROUGH`, el consumo total de CPU es `< 0.8%` de un núcleo.

---

#### `[TICKET-08]` Servidor IPC D-Bus (`org.mint.InkToolbar`) y exportación segura PNG

* **Etiquetas:** `ipc-backend`, `security`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Exponer la interfaz `org.mint.InkToolbar.Control1` exclusivamente en el **Session Bus** de D-Bus (actuando también como lock de instancia única) con los métodos de tinta/pizarra (`SetTool`, `SetBackdrop`, `SetColor`, `ClearCanvas`, `Undo`, `ExportSnapshot`), métodos de cronómetro (`TimerStart`, `TimerPause`, `TimerReset`, `TimerConfigure`, `GetTimerState`) y la señal `TimerThresholdReached`. Implementar validación estricta de argumentos y protección contra *Path Traversal*.
* **Checklist de implementación:**
  - [ ] Registrar el nombre `org.mint.InkToolbar` en `DBUS_SESSION_BUS_ADDRESS` (prohibido el System Bus).
  - [ ] Validar entradas: enum de herramientas/modos, regex `^#[0-9A-Fa-f]{6}$` para colores y rango `[10, 86400]` segundos para `TimerConfigure`, retornando `org.mint.InkToolbar.Error.InvalidArgument`.
  - [ ] En `ExportSnapshot(file_path)`, canonicalizar ruta con `realpath` y verificar prefijo `$HOME` (rechazando con `org.mint.InkToolbar.Error.PermissionDenied` cualquier ruta externa). Capturar escritorio + capa de tinta excluyendo la `Ventana Barra`.
* **Criterios de Aceptación (Definition of Done):**
  - Invocar `ExportSnapshot("/etc/cron.d/malicious.png")` devuelve `org.mint.InkToolbar.Error.PermissionDenied` y no escribe en disco.
  - Invocar `TimerConfigure("COUNTDOWN", 0)` devuelve `org.mint.InkToolbar.Error.InvalidArgument` sin alterar el estado del temporizador.

---

#### `[TICKET-09]` Atajos globales (`XGrabKey`), multi-monitor (`XRandR`) y liberación ante bloqueo

* **Etiquetas:** `x11-system`, `security`, `alta-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Registrar los atajos de teclado globales con modificadores configurados en `config.json` mediante `XGrabKey` (y atajos locales como `E`/`Esc` en modo lienzo activo), suscribir cambios de topología de pantalla `XRandR` (`RRScreenChangeNotify` + reubicación al monitor de la barra) y conectar un *listener* D-Bus multi-DE (`org.cinnamon.ScreenSaver`, `org.mate.ScreenSaver`, `org.freedesktop.ScreenSaver`, `org.freedesktop.login1`) que libere inmediatamente cualquier *grab* de entrada al bloquearse la sesión.
* **Checklist de implementación:**
  - [ ] Registrar únicamente combinaciones con modificadores definidas en `config.json` (`Control+Alt+D`, `Control+Alt+T`, etc.) considerando combinaciones de `NumLock`/`CapsLock` en X11 + manejo de `BadAccess`, y ejecutar `XUngrabKey` en el destructor/cierre.
  - [ ] Al recibir señal de bloqueo del salvapantallas, conmutar a `PASSTHROUGH` (limpiando pizarra negra/blanca) y liberar *grabs* de teclado/puntero en `< 50 ms` (manteniendo el cronómetro corriendo si estaba activo).
  - [ ] Escuchar `RRScreenChangeNotify` y fin de arrastre de la barra para ajustar la `Ventana Lienzo` al monitor donde está la `Ventana Barra` y escalar trazos si cambia la resolución.
* **Criterios de Aceptación (Definition of Done):**
  - Al bloquear pantalla con `cinnamon-screensaver` mientras se dibuja con `HIGHLIGHTER`, la aplicación vuelve a `PASSTHROUGH` en `< 50 ms` permitiendo escribir la contraseña sin interferencias.

---

#### `[TICKET-10]` Suite de pruebas automatizadas (Gherkin, D-Bus, reloj monotónico y SLAs)

* **Etiquetas:** `qa`, `testing`, `media-prioridad`, `sdd-v1.1`
* **Descripción técnica:** Crear la suite de pruebas automatizadas en GoogleTest (para `mint_ink_core` sin X11) y scripts de integración sobre `Xvfb` + compositor `picom` + `dbus-run-session` que verifique todos los escenarios Gherkin del SDD v1.2, casos borde de seguridad IPC y métricas de rendimiento.
* **Checklist de implementación:**
  - [ ] Pruebas unitarias de geometría del borrador (`ERASER_STROKE`), límites de `undoStack` (`200` trazos / `10,000` puntos) y máquina de estados del cronómetro monotónico.
  - [ ] Pruebas de integración D-Bus cubriendo todos los métodos, señales `TimerThresholdReached` y errores `InvalidArgument` / `PermissionDenied`.
  - [ ] Pruebas automatizadas en entorno `Xvfb` validando `XShape` *pass-through*, liberación de *grabs* ante señal de bloqueo de pantalla y medición de consumo de CPU/RAM en reposo.
* **Criterios de Aceptación (Definition of Done):**
  - El 100% de los 7 escenarios Gherkin del SDD v1.1 pasan en el pipeline de integración continua con cobertura de código `>= 85%` en módulos core e IPC.