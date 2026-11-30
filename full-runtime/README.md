# Runtime completo y referencia nativa

El código del juego se traduce estáticamente a C y se enlaza con el runtime de
gc-recomp. No se interpreta la CPU PowerPC. Esta referencia permite comprobar el
arranque antes de trasladarlo a Switch; sus resultados son de PC, no de consola.

## Resultado observado

La ejecución original llega a `Licensed by Nintendo`, al logo de Konami y al menú
**New Game / Load Game**. El capturador ejecuta las instrucciones recompiladas,
decodifica el FIFO GX y dibuja con Starlet/GLES sobre Mesa llvmpipe. Las capturas no
son imágenes extraídas que el frontend sustituya por frames. Un run de 85 segundos
de reloj host terminó con 869,497 dibujos, 1,286 copias de pantalla y tres fibers.
Estas cifras son actividad, no una medición de FPS ni equivalencia del juego entero.

`private/full-runtime/captures-free/frame-840.png` muestra el menú. Los logs del
run son `private/full-runtime/capture-free.log`. Se han visto diferencias visuales
en los contornos del texto; la fidelidad GX completa no está establecida.

## Adaptaciones

- `game.cfg` identifica `OSSaveContext` en `80032494`, `OSLoadContext` en `80032514`
  y RealMode/BAT en `80034138`. El punto de reanudación se conserva en cada llamada
  a SaveContext. La identificación procede de las instrucciones originales y las
  llamadas del planificador en `private/analysis/asm/auto_03_80005BA0_text.s`.
- `prepare.py` conserva intacto el checkout fijado de gc-recomp y crea copias
  privadas para GCC/x86-64, SIMD y muestreo. `fiber_x86_64.S` sirve solo al host;
  Switch usa la implementación AArch64 original.
- `portable.py` y `memory_portable.cpp` eliminan la dependencia de mapas virtuales
  de 4 GiB: MEM1 24 MiB, ARAM 16 MiB, locked cache 64 KiB y alias comprobados.
  Nueve primitivas CPU validan el rango completo. Se adaptan también HLE y DMA.
- La generación de páginas devuelve 0: el renderer debe comparar el contenido,
  sin asumir que una textura o geometría sigue intacta. No hay señales/mprotect.
- `ax/` procesa listas y voces del DSP AX identificado en este juego. Incluye
  coeficientes de reemplazo libres de Dolphin, con procedencia y hash fijados.

La traducción conserva un destino estático sin resolver: `bla 0x60` del fragmento
de vector de depuración. No se sustituye por éxito. Los destinos de llamada
desconocidos fallan explícitamente; este arranque no demuestra todos los caminos.

## Reproducción

Desde PowerShell en la raíz del proyecto:

```powershell
python full-runtime/prepare.py
python full-runtime/ax/prepare_coefficients.py
python full-runtime/ax/prepare_sources.py
python full-runtime/portable.py
wsl -d Ubuntu-24.04 -e bash /mnt/c/Users/Usuario/Documents/port/serenia/falsebound-switch/scripts/build-portable-host.sh
```

Dentro de WSL, el ejecutable `private/portable-runtime/build/falsebound-capture`
recibe `RVZ DIRECTORIO_CAPTURAS SEGUNDOS`. Usa `LIBGL_ALWAYS_SOFTWARE=1` y permite
`GCRT_INPUT='12:start,12.3:-,24:a,24.2:-'` para entradas temporizadas. Las filas de
GLES se invierten al escribir PPM; PNG es únicamente conversión del frame capturado.

## Pruebas y límites

Fibers con retorno doble y mapa portable pasan pruebas dedicadas; los límites de
memoria pasan ASan/UBSan. AX tiene pruebas de mezcla/PCM16 con sanitizadores. Las
adaptaciones de disco verifican DOL exacto desde RVZ y lecturas concurrentes.

Faltan validación extensa de combate/campaña, fidelidad GX/DSP y rendimiento,
guardado real en consola, gestión de todos los tipos de DSP task y cualquier
código cargado posteriormente. El menú Extra sigue aplazado.
