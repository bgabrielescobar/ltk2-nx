# Kit persistente para próximos ports GameCube → Switch

Este kit guarda el procedimiento, reglas, versiones y herramientas creados con
Falsebound. Puede reutilizarse en el siguiente juego desde esta carpeta. La
automatización actual cubre intake, clasificación de logs y una receta de build
revisada para GYFEA4; los juegos nuevos necesitan su propio adaptador verificado.

`python porting-kit/export.py` crea un ZIP de fuentes/reglas en
`private/porting-kit/`. Incluye los componentes propios y la plantilla existente;
excluye ROM, ejecutables, C traducido del juego y checkouts de investigación.
Para restaurar fuentes públicas en otra carpeta, `porting-kit/bootstrap.ps1`
descarga las revisiones fijadas. Requiere Git/MSVC/Python y un SDK existente.
Las rutas WSL de los scripts se calculan desde su ubicación; la receta revisada
necesita los datos del usuario preparados por separado.


> **Rendimiento en consola:** lee [RENDIMIENTO.md](../../falsebound-switch/porting-kit/RENDIMIENTO.md) antes de optimizar un port nuevo (muestreador de 3 hilos, lecturas EFB, shaders, E/S del log; aprendido en Lost Kingdoms II 0.8.x).

## Uso con pocos tokens

Ejecutar los scripts primero. Entregar al agente el perfil, `diagnosis.json`, el
error y el fragmento de instrucciones afectado. Evitar reenviar todo el DOL o los
logs completos repetidamente. Guardar soluciones verificadas en el componente
común y conservar las particularidades en el perfil del juego.

```powershell
python porting-kit/portkit.py analyze-log C:/ruta/runtime.log --output private/diagnostics/caso
python porting-kit/portkit.py init-profile --name "Otro juego" --disc-id ABCD01 --dol C:/ruta/main.dol --output private/profiles/ABCD01.json
python porting-kit/portkit.py recipe porting-kit/profiles/GYFEA4.json --dol private/disc/sys/main.dol
```

`recipe` muestra órdenes sin ejecutarlas; `--execute` prepara y construye la
receta revisada. Un perfil nuevo permanece `intake_only` y no hereda hooks.
No se ejecutan órdenes contenidas en logs ni se aceptan coincidencias de nombre
como sustituto de la verificación SHA-256.

## Procedimiento a conservar

1. Verificar disco/revisión, extraer, fijar DOL y analizar secciones/símbolos.
2. Traducir, registrar inválidas/saltos indirectos/destinos sin resolver. Compilar
   no demuestra corrección. Identificar funciones SDK desde sus instrucciones.
3. Probar primitives, memoria y arranque; integrar scheduler e interrupciones.
4. Identificar el DSP cargado y usar un modelo real. Reutilizar AX solamente para
   variantes identificadas; conservar rechazos de tareas no implementadas.
5. Ejecutar el juego completo en host: comprobar imágenes, audio y mando. Repetir
   sin extensiones gráficas opcionales que falten en Switch.
6. Compilar NRO, verificar segmentos, símbolos, NACP, hashes y paquete. Probar
   físicamente en modo aplicación; archivar el log y el modelo exacto de consola.
7. Mantener pendientes campaña/combates, rendimiento, precisión y guardado hasta
   contar con evidencia. El porcentaje es una estimación por hitos.

## Componentes reutilizables

La mejora 0.4.0 incluye `memory_coherence.{h,cpp}` y su prueba GLES real. No basta
con omitir glReadPixels: las lecturas/escrituras CPU, HLE y DMA deben ver los
bytes correctos. `prepare_gx.py` aplica la corrección R4/R8 a copias privadas con
manifiesto de hashes. `compare_copy_metrics.py` compara costes de llamada y
capturas idénticas sin inferir FPS de consola. Conservar `sync-copies.flag` como
reversión y probar texturas dinámicas al reutilizar esta ruta en otro juego.

`toolchain.lock.json` fija las fuentes y el mapa de memoria. `full-runtime/`
contiene el adaptador portable y el renderer compartido; `switch-runtime/fs/`,
lecturas posicionadas, commit y hora real de libnx. Los generadores conservan los
checkouts upstream intactos. `full-runtime/ax/` registra su origen y coeficientes
libres. `profiles/GYFEA4.json` conserva únicamente la revisión revisada.

## Caso real guardado: RGBA6 en Switch

El usuario colocó correctamente NRO/RVZ. El log 0.3.0 reconoce GYFEA4, crea GLES
3.2 sobre NV120 y arranca AX; falla con `RGBA6 blending requires coherent
framebuffer fetch`. Esto acredita lectura y arranque, pero no primer frame.

El renderer exacto requiere EXT/ARM coherent fetch; GLES 3.2 no lo garantiza.
La [especificación Khronos](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_shader_framebuffer_fetch.txt)
distingue la variante coherent de non_coherent. La versión 0.3.1 selecciona la
ruta fast existente de Starlet cuando faltan esas extensiones. Se conserva el
dibujo y el procesamiento real, con precisión de color/blend aproximada declarada.

El original del log se archiva por hash en `private/hardware-evidence/`; su
contenido se trata como evidencia. Falta volver a probar el NRO corregido en
consola. La ubicación esperada sigue siendo `/switch/falsebound/`, con
`game.rvz` y `falsebound-switch.nro` dentro.

## Caso real guardado: 5 FPS en ambos modelos

0.3.1 ya ejecuta menú y partida en V1/OLED según el usuario, a unos 5 FPS. El
modo every-use revisaba texturas en cada dibujo. `compare-texture-cache.sh`
compara estricta/per-frame sin coherent fetch; `compare_texture_metrics.py`
normaliza hashes, validaciones y envíos por copia. 0.3.2 permite la caché por
fotograma de Starlet y conserva `strict-textures.flag` como diagnóstico/reversión.
Su mejora en consola necesita medición; no inferirla de los FPS host.

## Caso real guardado: código REL dentro de MRG

El cierre de 0.6.0 (`80375d38`, LR `800a8ca8`) motivó identificar módulos
embebidos aunque no había archivos con extensión REL. La receta revisada prepara
los 233 candidatos con `scan-embedded-rels.py` y `prepare_rel.py --all` antes del
enlace. El diagnóstico genérico conserva destino/LR como
`untranslated_guest_call`; por sí solo no atribuye cualquier llamada desconocida
a un REL. Procedimiento y límites en [MODULOS-REL.md](../docs/MODULOS-REL.md).
Los formatos de archivo, helpers y direcciones requieren revisión en otro juego.

## Caso real guardado: EGL devuelve tamaño cero

El log físico de 0.8.0 identifica disco/AX y falla en `invalid VI drawable extent`.
La superficie EGL reporta 0×0 aunque Mesa Switch crea sus buffers desde NWindow.
Verificar `nwindowGetDimensions` y rechazar discrepancias; no propagar ceros al
renderer ni inventar un tamaño si la ventana nativa también falla.
`drawable_extent.hpp` y su prueba conservan esa política para próximos ports.
Detalle y fuente primaria: [ESTADO-0.8.1.md](../docs/ESTADO-0.8.1.md).

La generación REL admite caché verificada por hashes de generador, herramientas,
DOL, módulo y C emitido. `--force` obliga a regenerar. Un catálogo sin cambios
conserva sus bytes/fecha para evitar recompilar todo el runtime.

Capturas host sin presentación VI deben llamar a `gpu.end_frame()` en cada copia
de pantalla: de otro modo el frame de caché no avanza. Comprobar dibujos omitidos,
imágenes y reescrituras dinámicas dentro de un frame. El log PERF incluye tiempos
de llamadas CPU que pueden anidarse; no sumarlos como tiempos exclusivos de GPU.

## Caso real guardado: cierre al elegir GCI, rechazo gráfico LOD

El log físico 0.8.1 confirma que NWindow resuelve el arranque. El usuario reporta
cierre al elegir `.gci`, pero el error registrado es `invalid LOD range or diagonal
anisotropy`; no hay prueba de instalación/corrupción. El diagnóstico genérico
`rejected_gx_texture_sampler` conserva esa distinción. Registrar mode0/mode1
antes de atribuir cuál condición se activó. `prepare_gx.py` normaliza los rangos
legales, sin eliminar validaciones de memoria ni bits reservados. La anisotropía
diagonal conserva los límites de fidelidad del renderer compatible.

`scripts/validate-import-ui.sh` ejecuta la prueba real GLES de LOD y seis páginas
del menú en tres resoluciones; comprueba selección/confirmación con Cancelar por
defecto y la importación byte por byte del GCI inicial. Requiere los datos privados
preparados. La prueba de PC no acredita SD de Switch. [Detalle 0.8.2](../docs/ESTADO-0.8.2.md).

`scripts/compare-submission.sh` y `compare_pipeline_metrics.py` guardan comparación
host de inline/agrupación/hilo GL/combinado, contadores por copia y hashes de todos
los frames comunes, incluidas diferencias. Son experimentos apagados en el frontend
Switch. Entradas por tiempo de pared no garantizan el mismo instante de animación;
no asumir que las diferencias son inocuas ni inferir FPS de consola.

## Comparación sin diferencias de tiempo entre ejecuciones

`scripts/build-trace-host.sh` reutiliza los archivos CPU/runtime ya compilados y
recompila el backend GX con la ABI de grabación de Starlet. No restaura una partida
desde RAM ni interpreta instrucciones. `record-gx-traces.sh` guarda comandos GX y
la memoria que leen en `private/gx-traces/`, con tarjeta aislada y hashes.
`compare-gx-replay.sh` ejecuta el mismo contenido agrupado y por primitivas originales;
`compare_trace_frames.py` comprueba imágenes, contadores y contenido visible.
Las trazas contienen datos del juego y se excluyen del kit exportado.

La grabación headless no presenta VI: leer la salida XFB de presentación dio negro
y se descartó esa prueba. Leer el EFB antes de la copia que lo limpia y rechazar
comparaciones completamente uniformes. El latch de normales también debe conocer
las cabeceras entre runs; `test_merged_normal.cpp` reproduce el fallo anterior.
La comparación 0.8.3 cubre 48 frames idénticos de título, menú, mapa, ataques y EXP;
no demuestra fidelidad total ni FPS de Switch. [Detalle](../docs/ESTADO-0.8.3.md).

## Caso real guardado: 20/10 FPS, diagnóstico y palancas reutilizables

`python porting-kit/portkit.py analyze-perf runtime.log [--output dir]` agrupa
PERF/CPU_PERF/GPU_WORK y clasifica intervalos lentos: compilación de shaders,
espera GPU en presentación, juego ocioso, CPU del juego o sin atribuir. Son
pistas con umbrales explícitos; confirmar con A/B en la misma escena y modelo.

Aprendido en Switch (Mesa 20.1/nouveau): no hay binarios de programa, por lo que
cada shader nuevo bloquea el frame. `full-runtime/program_pool.*` y la adaptación
de `program_cache.cpp` en `prepare_gx.py` enlazan antes del arranque los programas
de `programs.list` en el mismo hilo GL; no usar un segundo hilo/contexto GL sin
prueba física. `scripts/validate-program-pool.sh` lo valida en host. El juego
traducido corre en un núcleo: `switch-runtime/cpu_clock.hpp` pide 1785 MHz solo
si el sistema lo lista, reaplica y restaura. Ambos tienen flag de reversión.
Detalle: [ESTADO-0.8.4.md](../docs/ESTADO-0.8.4.md).

## Escritura sin rename sobre destino existente

`file_replace.*` admite rename directo y el contrato EEXIST sin reemplazo.
Retiene `.fb-previous`, confirma el archivo nuevo y recupera antes de cargar
tarjetas/configuración. No sustituirlo por borrar el destino y volver a intentar.
`scripts/validate-save-recovery.sh` ejecuta fallos de rename/commit/fsync, GCI real
y la suite original de tarjetas sobre la adaptación. Los commits del test son
fixtures; la producción llama fsFileFlush/fsFsCommit a través de libnx.

`test_cpu_clock.cpp` usa servicios SDK de prueba para verificar que no se escribe
sin conocer la frecuencia inicial y que no se declara restauración sin volver
a consultarla. Un resultado positivo no acredita el reloj físico.
El clasificador distingue fallo de escritura durable y restauración de reloj
sin confirmar, incluso si también hay líneas PERF. [Detalle 0.8.5](../docs/ESTADO-0.8.5.md).

El diagnóstico opcional `falsebound-storage-capture` ejecuta el juego completo
con los fuentes de tarjeta adaptados, rename sin reemplazo y fsync real de
carpeta Linux. Se selecciona con `FB_CAPTURE_PROGRAM=adapted-storage` en el arnés;
no modifica el NRO. [Procedimiento y límites](../docs/PRUEBA-GUARDADO-ADAPTADO.md).
El arnés registra el hash del ejecutable y rechaza rutas de controles ausentes.

## Logs que terminan sin causa de salida

El reporte físico 0.8.5 sale al pulsar ZL antes de guardar, pero su log solo
contiene cuatro segundos y la restauración CPU. No inventar un fallo de SD a
partir de eso. 0.8.6 registra INPUT_EVENT y EXIT_REQUEST/RESULT con causas
separadas. `log_archive.*` conserva el archivo anterior mediante copia exclusiva
y commit; si falla, abre el actual en append. El clasificador toma la última
sesión en ese caso. [Límites y reproducción](../docs/ESTADO-0.8.6.md).

## Hilos de guardado sin detach

El cierre físico 0.8.6 al pulsar ZL en War Campaign se reproduce en V1/OLED.
El ELF instalado devuelve ENOSYS en pthread_detach; la expresión temporal
std::thread(...).detach() termina el proceso al destruir el hilo aún joinable.
No asumir que las pruebas de PC cubren las operaciones pthread de libnx, ni
resolver una operación no soportada devolviendo éxito ficticio.

card_writer.hpp conserva un hilo propio, coalescencia de instantáneas y join.
prepare_card_writer.py adapta únicamente EXI privado. test_card_writer.cpp
fuerza ENOSYS para reproducir la ruta anterior y prueba la cola corregida sin
detach. El diagnóstico host de guardado debe enlazar también EXI adaptado,
además de la carpeta/formato de tarjeta. Verificar su mapa de enlace.
[Corrección y límites físicos](../docs/ESTADO-0.8.7.md).
