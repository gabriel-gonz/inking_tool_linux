# Mint Ink Slide Sync — integración ONLYOFFICE

Mint Ink Slide Sync sincroniza la diapositiva activa y la secuencia de identidades de diapositivas con Mint Ink Toolbar. Es un complemento de sistema: arranca en segundo plano con el editor, sin ocupar el panel lateral.

## Funcionamiento

- Escucha el evento nativo `onChangeCurrentSlide`.
- Consulta mediante `Asc.plugin.callCommand` la secuencia de diapositivas.
- Identifica cada diapositiva por su ID interno; como alternativas usa otros ID de la API, una huella de contenido o la posición.
- Durante la presentación escucha `onSlideShowSlideChanged` y `onSlideShowEnd`.
- Envía el índice base cero y las identidades al puente local `127.0.0.1:17643`.
- El puente entrega los datos a `PresentationSession`, que reconcilia identidades para conservar la correspondencia de trazos al insertar, reordenar o eliminar diapositivas.

- Informa el rectángulo de la diapositiva en pantalla.
- Al guardar en Mint Ink, recoge los trazos como imágenes PNG, los inserta en la presentación abierta y pide a ONLYOFFICE que la guarde. Si el guardado no se confirma, los retira.

El complemento no almacena trazos. Tras actualizarlo hay que reiniciar ONLYOFFICE.

## Requisitos

- Mint Ink Toolbar ejecutándose en Linux Mint/Ubuntu sobre X11.
- ONLYOFFICE Desktop Editors con API de complementos de presentación y `callCommand`.
- Puerto TCP local `17643` disponible en loopback IPv4.
- Complemento y aplicación nativa en el mismo equipo.

## Instalación en Linux

El paquete Debian de Mint Ink instala el complemento en las ubicaciones de ONLYOFFICE Desktop Editors reconocidas por el instalador. Para instalarlo manualmente:

1. Desde la raíz del repositorio:

   ```bash
   cd integrations/onlyoffice-plugin
   zip -r ../mint-ink-slide-sync.plugin config.json index.html index.js
   ```

2. En ONLYOFFICE Presentation abre **Plugins → Plugin Manager**.
3. Selecciona **Install plugin manually** e instala `integrations/mint-ink-slide-sync.plugin`.
4. Reinicia ONLYOFFICE.

## Instalación en Windows

El instalador NSIS copia el complemento en las ubicaciones de ONLYOFFICE Desktop Editors bajo `Program Files` y `%LOCALAPPDATA%`. Reinicia ONLYOFFICE después de instalar o actualizar Mint Ink.

## Verificación

1. Inicia Mint Ink Toolbar.
2. Abre una presentación PPTX en ONLYOFFICE.
3. Comprueba que Mint Ink Slide Sync figure instalado en el gestor de complementos.
4. Cambia entre diapositivas en el panel de miniaturas.
5. Dibuja en una diapositiva y cambia a otra: cada trazo debe seguir a la suya.

Si aparece un error de conexión, comprueba que Mint Ink está ejecutándose y que el puerto 17643 no está ocupado. Los diagnósticos del complemento aparecen en la consola de desarrollador de ONLYOFFICE.

## Seguridad y privacidad

El puente escucha exclusivamente en `127.0.0.1`, valida Host y Origin y evita CORS comodín. Solo se aceptan los orígenes `file://` (el que envía Desktop Editors) y `null` (origen opaco); como cualquier página puede producir `null` desde un iframe sandboxed, esta comprobación no constituye autenticación fuerte y no debe considerarse protección completa frente a páginas web maliciosas. El identificador de protocolo incluido en el complemento es estático y público, no una credencial secreta. El puente recibe metadatos de diapositivas y el nombre del archivo; entrega los trazos pendientes únicamente al origen `file://`. La autenticación con nonce de sesión sigue siendo una mejora pendiente antes de tratar este servicio como una frontera de seguridad.

## Limitaciones

- La API de ONLYOFFICE no proporciona al complemento una confirmación fiable del estado dirty/guardado.
- La sincronización de identidades depende de las capacidades de la versión instalada; el ID interno es una propiedad no expuesta por la API y, si no se encuentra, las alternativas pueden cambiar al editar la diapositiva.
- Este puente local corresponde al backend Linux; instalar el complemento en Windows no habilita por sí solo esta vía de sincronización.
