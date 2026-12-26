# Estrategia de pruebas

## Pruebas unitarias

El target `mint_ink_core_tests` se construye con GoogleTest y valida lógica compartida sin depender de una aplicación anfitriona abierta.

```bash
ctest --test-dir build --output-on-failure
# Windows
ctest --test-dir build-win --output-on-failure
```

Áreas cubiertas por los tests observados en `tests/unit/test_core.cpp`:

- Clasificación de anfitriones a partir del título/clase de ventana.
- Huella de documento (ruta, tamaño y fecha de modificación).
- Estado de lienzo, trazos, herramientas y borrador.
- Sesión de presentación y cambios de página.
- Reconciliación de IDs estables al reordenar, insertar o eliminar diapositivas.
- Rechazo de documentos que no tienen ruta utilizable.
- Matching de miniaturas.

## Integración headless X11

```bash
./tests/integration/test_headless_x11.sh ./build/mint-ink-toolbar
```

El script utiliza Xvfb, D-Bus y picom. Comprueba el arranque y versión del binario, métodos D-Bus de herramienta/color/fondo, temporizador, rechazo de rutas de exportación no permitidas, exportación PNG, directorio de imágenes localizado, portapapeles PNG, señal de bloqueo de pantalla y comportamiento de instancia única.

Dependencias relevantes: `xvfb`, `dbus-x11`, `picom`, `xclip` y utilidades del sistema utilizadas por el script.

## Verificación manual por plataforma

La prueba headless no reemplaza la validación con editores reales. Para cada editor y sistema operativo registrar:

1. Versión del editor, sistema operativo y tipo de paquete (DEB/Flatpak/MSI/otro).
2. Documento PPTX/PPTM de prueba y número de diapositivas.
3. Inicio de la anotación solo después de identificar documento y diapositiva.
4. Cambio entre diapositivas y conservación de trazos.
5. Inserción, eliminación y reordenamiento de diapositivas.
6. Guardado, cierre y reapertura; comprobar persistencia y ausencia de duplicados.
7. Resultado y logs relevantes, distinguiendo éxito del editor y detección del archivo por Mint Ink.

## Matriz de validación conocida

| Área | Estado documentable |
|---|---|
| Lógica de identidad estable | Hay pruebas unitarias explícitas para reordenamiento, inserción y eliminación. |
| D-Bus / overlay X11 | El script headless contiene comprobaciones funcionales. Debe ejecutarse en el commit que se vaya a publicar. |
| PowerPoint COM | Existe backend Win32 para resolver documento, consultar selección, exportar PDF/PNG y guardar anotaciones. Requiere prueba en Windows con PowerPoint real. |
| DeckCraft | Existe adaptador CLI/control local. Requiere DeckCraft instalado y servidor de control activo. |
| ONLYOFFICE | Existe plugin bridge y coordinador de guardado; la confirmación del guardado tiene limitaciones descritas en `integrations.md`. |
| LibreOffice Impress | Se reconoce como anfitrión para acciones; no atribuirle persistencia avanzada sin evidencia de prueba específica. |

## Resultado de esta auditoría documental

Se inspeccionaron los archivos fuente y scripts referenciados en esta documentación. Esta tarea no ejecutó compilaciones ni pruebas en Linux/Windows ni abrió aplicaciones de presentación. Por tanto, no se declara un nuevo resultado de CI ni una validación manual realizada durante esta auditoría.
