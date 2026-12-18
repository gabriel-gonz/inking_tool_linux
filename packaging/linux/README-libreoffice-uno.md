# Integración UNO con LibreOffice Impress

Mint Ink consulta la selección de Impress mediante un listener UNO local. Esto
permite leer el documento activo y la diapositiva actual sin inferirla por una
captura de pantalla.

## Requisitos

- LibreOffice Impress.
- Python 3.
- El módulo pyuno de la misma distribución/versión de LibreOffice (en Debian y
  Linux Mint normalmente se instala con el paquete `python3-uno`).

## Iniciar LibreOffice con UNO habilitado

LibreOffice debe iniciarse con un listener UNO. Si ya hay una instancia abierta,
ciérrala primero y luego inicia Impress desde una terminal:

```bash
soffice --impress --accept='socket,host=127.0.0.1,port=2002;urp;StarOffice.ServiceManager'
```

Abre la presentación PPTX en esa instancia. El listener queda limitado a
localhost; no lo expongas en una interfaz de red.

Si tu distribución utiliza el ejecutable `libreoffice`, también puedes usar:

```bash
libreoffice --impress --accept='socket,host=127.0.0.1,port=2002;urp;StarOffice.ServiceManager'
```

## Comprobación

Con la presentación abierta, ejecuta el puente de diagnóstico desde el árbol
del proyecto:

```bash
python3 packaging/linux/libreoffice_uno_bridge.py inspect \
  --expected-path "/ruta/completa/a/tu-presentacion.pptx" --port 2002
```

La salida correcta es un JSON con `active_slide`, `total_slides` y `slide_ids`.
Los identificadores se basan en el nombre persistente de cada página de Impress
y se validan para evitar valores vacíos o duplicados.

## Seguridad y límites

- Si no hay listener, pyuno no está instalado, el documento no coincide o la
  identidad de una diapositiva no es fiable, Mint Ink no debe sincronizar ni
  iniciar un trazo con una página adivinada.
- El puente solo acepta el documento cuya ruta completa coincide con la ruta
  detectada por Mint Ink.
- El listener usa `127.0.0.1`; no debe cambiarse a `0.0.0.0`.
- El comando `save` del puente guarda el documento activo de LibreOffice. No
  forma parte del flujo de exportación de anotaciones de Mint Ink; se mantiene
  separado para evitar guardar accidentalmente el archivo anfitrión.
