# Pruebas y validación

## Automatización definida por CMake

Target GoogleTest: `mint_ink_core_tests`.

```bash
ctest --test-dir build --output-on-failure
ctest --test-dir build-win --output-on-failure
```

Los tests cubren lógica compartida: parser de títulos/documentos, huella, estado de canvas, sesión por página, reconciliación de IDs estables, inserción/eliminación/reordenamiento, rechazo de secuencias inválidas, matching visual, trazos pendientes por documento y confirmación de cambios de presencia.

Estas pruebas no simulan la ventana real, el protocolo de plugins ni el ciclo de eventos de los editores.

## Integración headless X11

```bash
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

El script ejecuta Xvfb, D-Bus y picom; verifica versión, arranque, llamadas D-Bus para herramientas/color/fondo, validación del temporizador, rechazo de rutas no permitidas, exportación PNG, directorio de imágenes localizado, portapapeles PNG, señal de bloqueo y single-instance.

## CI del repositorio

`.github/workflows/ci.yml` define:
- Ubuntu 24.04: dependencias X11, build Release, tests unitarios e integración headless.
- Windows latest con MSYS2 UCRT64: build Release y tests unitarios.

En el momento de esta auditoría, la ejecución #13 del commit `6f7bf48` tenía Linux completado con éxito y Windows aún en progreso. Ver [run #13](https://github.com/gabriel-gonz/inking_tool_linux/actions/runs/51955736363) antes de publicar un estado final; no presentar el workflow completo como aprobado mientras siga pendiente.

## Matriz funcional (estado actual)

| Área | Evidencia automatizada | Validación real |
|---|---|---|
| Core / identidad estable | Tests unitarios explícitos | Lógica core cubierta; no prueba API de host |
| Overlay / D-Bus X11 | Script headless | CI Linux reportó éxito en ejecución #13 |
| PowerPoint COM | No reproducido por CI | Validado previamente según historial; regresión #8 no lo afecta |
| ONLYOFFICE plugin + bridge | Sin prueba end-to-end de editor real | Regresión abierta #8: edición y presentación |
| DeckCraft CLI | Sin prueba end-to-end de editor real | Regresión abierta #8: edición |
| Impress | Sin test de integración específico | Solo host detectado/atajos documentados; ampliar validación |

## Casos manuales de regresión

Para ONLYOFFICE:
1. Abrir PPTX en modo edición.
2. Dibujar en una diapositiva y cambiar a otra.
3. Confirmar asociación de trazos.
4. Iniciar presentación desde Mint Ink y avanzar/retroceder.
5. Cambiar documento y confirmar reinicio del estado del plugin.

Para DeckCraft:
1. Abrir PPTX con servidor 7979.
2. Dibujar y cambiar selección en edición.
3. Confirmar que cada trazo sigue su diapositiva.
4. Insertar/reordenar y repetir.

Para PowerPoint:
- Verificar ventana COM exacta, selección e IDs; guardar/reabrir; no introducir regresiones al corregir otros adaptadores.

Para el aviso de guardado (con cada editor):
1. Dibujar e iniciar la presentación desde la barra, con el teclado y con el botón del editor.
2. Salir con Esc y con la barra: el aviso debe salir antes; probar las tres respuestas.
3. Salir con el menú del editor: el aviso sale después.
4. Cerrar la presentación y cerrar Mint Ink con trazos pendientes.
5. Alternar entre dos presentaciones y comprobar que cada una conserva sus trazos.

En diciembre de 2026 se probó en un X11 virtual con LibreOffice Impress (inicio, salida y cierre) y con un editor simulado (dos presentaciones y cierre de Mint Ink). Falta con DeckCraft, ONLYOFFICE, PowerPoint y en un Windows real.

Para el guardado en el editor (DeckCraft y ONLYOFFICE):
1. Dibujar en dos diapositivas y guardar: la imagen aparece en el editor en el mismo lugar y la pizarra queda limpia.
2. Guardar otra vez con un trazo nuevo: no se duplica lo anterior.
3. Dibujar proyectando y guardar. ONLYOFFICE lo hace al salir.
4. Provocar un fallo de guardado: no queda nada insertado y los trazos siguen en la pizarra.
5. Con zoom, paneles y escala de pantalla distintos, comprobar la posición.

El 27 de diciembre de 2026 se probó con DeckCraft 0.20.0 y ONLYOFFICE 10.0.0 reales en un X11 virtual, con un gestor de ventanas mínimo. Falta en un escritorio Cinnamon real, con varios monitores y con ONLYOFFICE Flatpak.

Registrar versiones de SO/editor, modo, archivo, pasos, logs y resultado. La incidencia #8 debe cerrarse solo tras pruebas con editores reales y pruebas de regresión asociadas.
