# Prototipo nativo completo para Switch

**0.8.4 experimental (rendimiento):** tres cambios, cada uno con su reversión:

- CPU a 1785 MHz (velocidad oficial de boost, solo si el sistema la ofrece); GPU y
  memoria sin tocar. Se reaplica al acoplar/desacoplar y se restaura al salir.
  Más consumo de batería y calor. `normal-clock.flag` la desactiva.
- Mesa Switch no ofrece binarios de programa: cada shader nuevo bloqueaba el frame.
  Ahora se guarda `shader-cache/programs.list` y, en el siguiente arranque, esos
  programas se enlazan antes de iniciar el juego (máximo 12 s). La primera sesión
  sigue teniendo tirones; mejora a partir de la segunda. `no-shader-prewarm.flag`
  lo desactiva; borrar `programs.list` reinicia la lista.
- `CPU_PERF` en runtime.log separa CPU ocupada, espera del juego y limitador.
  `python porting-kit/portkit.py analyze-perf runtime.log` clasifica los intervalos lentos.

No se ha medido aún en consola; enviar `runtime.log` de V1 y OLED en la misma escena.

## Historial de 0.8.3

**0.8.5 experimental:** protege la sustitución de partidas existentes, recupera
`.fb-previous` antes de leer la tarjeta y corrige la restauración del reloj CPU.
Pasan 21 pruebas de regresión host. Conserva agrupación GX, LOD/EGL, 233 módulos,
Extra, GCI y el pool de shaders. `normal-clock.flag` desactiva el boost CPU;
`no-shader-prewarm.flag` desactiva la precarga. Falta validar este NRO en consola.
Copiar `switch/` del ZIP y reemplazar el NRO; el RVZ permanece en
`/switch/falsebound/game.rvz`. Iniciar en modo aplicación.
Falta probar esta corrección físicamente y medir FPS. Estados exactos pendientes.
[Estado actual](../docs/ESTADO-0.8.5.md).

## Historial de 0.8.0

**0.8.0 experimental:** integra 233 módulos REL nativos. En PC el combate supera
Needle Sprinkler y continúa con más ataques sin cierre; 11 pruebas pasan.
Falta comprobar Challenge en consola, terminar la batalla y medir rendimiento.
Copiar `switch/` del ZIP a la raíz de la microSD y reemplazar el NRO anterior.
El RVZ sigue en `/switch/falsebound/game.rvz`. Iniciar en modo aplicación.
Conserva las funciones de 0.7.0 descritas debajo. Los estados instantáneos exactos
todavía no están implementados. [Estado actual](../docs/ESTADO-0.8.md).

## Historial de 0.7.0

**0.7.0:** Extra → Partidas importa GCI desde `/switch/falsebound/imports/`,
con backup y cierre antes de instalar. Incluye una partida inicial de Yugi.
Arranque rápido omite introducciones. Video añade salida 720p/1080p y Realce:
es escalado de salida, con el detalle interno original. Estados exactos aún
pendientes. Challenge puede detenerse por módulos REL sin traducir. Ver
[estado 0.7.0](../docs/ESTADO-0.7.md). La UI/resize/SD nuevos necesitan prueba física.

## Historial de 0.6.0

**Actual: 0.6.0 experimental.** FPS visibles arriba a la izquierda; **−** abre
Extra (cruceta, A para cambiar, B para volver). Incluye límite 30/60, calidad
Nítida/Suave y EXP/dinero x1/x2/x3/x5. El límite no garantiza esa velocidad.
Opciones en `extra.ini`; guardado original habilitado en `saves/USA/Card A/`.
Z guarda en el mapa previo a misión. UI/SD nuevas requieren prueba física.
Una animación de combate aún llama a un REL pendiente de traducir y puede
detener el juego. Alcance y pruebas: [estado 0.6.0](../docs/ESTADO-0.6.md).

## Historial hasta 0.4.0

Este frontend enlaza las 2,752 funciones recompiladas con el runtime, AX y
Starlet GLES. Usa el mismo mapa portable comprobado en PC. El log aportado por
el usuario confirma que 0.3.0 abre el RVZ y arranca CPU/DSP en Switch, pero se
detiene en RGBA6/coherent framebuffer fetch antes del primer frame. La versión
**0.3.1** incorporó render compatible; el usuario confirmó que ejecuta menú y
partida en V1/OLED, aproximadamente a **5 FPS**. **0.3.2** reduce comprobaciones
repetidas de texturas y registra mediciones. Su rendimiento físico sigue pendiente.

El log físico 0.3.2 recibido mide 14.86 FPS de mediana en 67 intervalos, con
tramos a 30 FPS; se desconoce el modelo de ese archivo. **0.4.0 experimental**
mantiene copias de textura en GPU y sincroniza sus bytes antes de accesos CPU/DMA.
Pasó cinco pruebas host y un arranque gráfico con audio. Falta medirla físicamente.
Un archivo vacío `sync-copies.flag` en `/switch/falsebound/` vuelve a las copias
síncronas para comparar. No cambiar las dos flags a la vez al buscar una regresión.

## Construcción

Preparar antes `full-runtime/` según su README. Después:

```powershell
python switch-runtime/prepare.py
python switch-runtime/fs/prepare.py
wsl -d Ubuntu-24.04 -e bash /mnt/c/Users/Usuario/Documents/port/serenia/falsebound-switch/scripts/build-full-switch.sh
```

El resultado se escribe en `private/switch-runtime/falsebound-switch.nro` y su
SHA-256 en `checksum.txt`. La compilación usa devkitA64/libnx y las bibliotecas
SDL2/EGL/GLES del SDK existente. El RVZ no se incorpora al NRO.

En 0.3.1, `Renderer: compatibility-fast` en el log indica la ruta sin coherent
fetch. Conserva los dibujos y aproxima precisión RGBA6/color/blending. Se probó
en host con las extensiones coherent desactivadas; esto no sustituye la prueba
en consola. `GL_EXT_shader_framebuffer_fetch_non_coherent` por sí sola no activa
la ruta exacta. El perfil y caso se conservan en `porting-kit/`.

0.3.2 utiliza la caché por fotograma de Starlet y permite agrupar dibujos. El modo
anterior revisaba y hasheaba las texturas en cada dibujo, incluso si se repetían.
`strict-textures.flag`, un archivo vacío en `/switch/falsebound/`, restaura ese
modo de diagnóstico. Si aparecen texturas incorrectas, conservar el log y comparar
con ese modo: las escrituras que cambian una textura dentro del mismo fotograma
necesitan validación adicional. No se inventan generaciones de páginas estables.

El log escribe líneas `PERF` cada dos segundos: `presents_fps` cuenta cambios de
pantalla efectivamente presentados, `copies_s` cuenta copias GX y el resto separa
llamadas de dibujo/copia, presentación/swap, audio, hashes y enlaces de shaders.
Los tiempos son de pared en CPU e incluyen esperas del driver. Algunos se anidan
(swap dentro de present, draw dentro de drain); no deben sumarse ni interpretarse
como mediciones exclusivas de GPU. No hay overclock ni omisión de dibujos.

## Instalación para pruebas

Copiar el NRO a `sdmc:/switch/falsebound/falsebound-switch.nro` y una copia del RVZ
verificado a `sdmc:/switch/falsebound/game.rvz`. Ejecutar desde hbmenu en modo
aplicación (abrir un título manteniendo R). El prototipo necesita más memoria
que los diagnósticos previos.

El log está en `sdmc:/switch/falsebound/runtime.log`. El juego debe iniciar su
secuencia original; no se muestra una pantalla pregrabada. **+ y − juntos**
cierran el prototipo cuando el bucle de retrace está activo. **+** solo corresponde
a Start de GameCube. A/B/X/Y conservan esos nombres; L/R son los gatillos; ZL/ZR,
Z; ambos sticks y la cruceta se asignan a sus equivalentes.

No se habilitan tarjetas de memoria todavía (`options.saves` vacío). La lógica
de archivos real está adaptada y probada en host, pero no se ha probado guardado
en una consola. Evitar interpretar una partida temporal como guardado persistente.

## Contrato de plataforma

El hilo nativo del juego tiene una pila explícita de 4 MiB; conserva en ese hilo
la propiedad del contexto EGL y los fibers originales AArch64. Las pilas de
fibers se asignan desde heap. Se conserva el temporizador con pthread/std::thread.
Las etiquetas de hilos y el profiler POSIX son solo diagnóstico y no sustituyen
servicios del juego. Los símbolos EGL se enlazan estáticamente, sin dlopen.

El audio AX real alimenta un stream SDL de 48 kHz. La cola se limita para evitar
acumulación sin límite cuando el renderer sea lento. El filtro DSP usa el
reemplazo libre de Dolphin; no se promete identidad con el hardware original.

Los errores de llamadas indirectas, memoria, comandos AX o renderizado se
registran y detienen; no se convierten en resultados correctos ficticios. Los
límites adicionales de AX y FS se documentan en sus respectivos README.
