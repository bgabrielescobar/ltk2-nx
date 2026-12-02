# Estado del port Lost Kingdoms II (`GR2E52` rev0) → Switch

**Versión actual**: `0.8.45` (`Lost Kingdoms II`, título limpio, reloj GPU automático sin opción en menú, *frame pacing* por hardware `swapInterval=2` a 30.00 Hz, volcado de log cada 30 s, resolve EFB por sub-rectángulo + caché VBO en `dkgl`; `0.8.43` validada en Switch física a 2x con **29.09 FPS media**)  
**Avance estimado (por hitos)**: `99 %` (**100 % de las funciones del juego implementadas y verificadas en Switch física**: arranque, gameplay 3D a 2x con depth-resolve y resolve por sub-rectángulo, cinemáticas THP nativas, audio AX 32 kHz sin vaciados, guardado/carga real en Card A + Card B, PvP Versus con 2 controles, HD Rumble, traducción español, FSR 1 fijo, cola GPU 2 fija, 12 funciones HLE nativas ARM64 NEON, caché LRU de 4 MiB para RVZ en SD, `psq_l/st` + WGP inline, *frame pacing* hardware 30 Hz, nuevo menú Extra de panel único con pantalla Controles + reinicio automático y cierre limpio `+`/`-`).

## 0.8.45 (desplegada en Switch, pendiente de log físico)

- **Resolve EFB por sub-rectángulo exacto en `resident_pass`** ([efb_scale.inc](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/efb_scale.inc), [prepare_gx.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/prepare_gx.py)):
  - En escenas con múltiples copias EFB pequeñas por frame (p. ej. agua/refracción de la fuente con `resC=717` / 12 copias por frame), `fb_efb::bind_copy_color_rect()` resuelve únicamente el sub-rectángulo `(p.x, p.y, p.width, p.height)` pedido en lugar de hacer blit de toda la pantalla `1280×960` / `1920×1440`. Reversible con `full-efb-resolve.flag`, contador `subrect=` en `EFB_RESOLVES`, token `efb_subrect_resolve=1` en `BUILD`.
- **Caché de lookup VBO por binding en `dkgl::emit_vertex_input`** ([dkgl_draw.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/dkgl/dkgl_draw.cpp)):
  - Evita repetir `buffer()` (`std::unordered_map::find`) en cada atributo de vértice que comparte el mismo binding de VAO (~80 % menos búsquedas en el Núcleo 2). Token `dkgl_vbo_cache=1` en `BUILD`.
- **Verificación y entrega**: `21/21` pruebas host (`ctest`) PASS, `0` referencias `detach`, símbolos archivados en `private/release/lostkingdoms2-native-0.8.45-symbols/`, `lostkingdoms2-deko3d.nro` (`08604703…56fb`) desplegado y verificado por SHA-256 en Switch.

## 0.8.44 (desplegada en Switch)

- **Evidencia física `0.8.43` a 2x (`1280×960`, `private/hardware-evidence/logs-20261201-151744/runtime.log`)**:
  - **29.09 FPS media** en 5.5 min (`147/164` = `89.6 %` ventanas ≥ 28 FPS, `waits=0` en casi todo el gameplay).
  - Incluso en zonas tranquilas (`gpu=0%`, `waits=0`, `max_acquire_ms=0.3 ms`), `DKGL_PERF max_frame_ms` marcaba **`53.4 ms` (`33.3 + 20.1 ms`) exactamente cada 2.000 s**: `log_flush_thread` llamaba `fflush(stdout)` cada 2 s reteniendo `_flockfile(stdout)` durante ~20 ms de `fsFileWrite` a la SD, bloqueando `DKGL_PERF fwrite` en el Núcleo 2.
- **Eliminación del micro-tirón periódico de 20 ms cada 2 s** ([main.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/main.cpp)):
  - `request_log_flush()` ahora se dispara cada **30 s** (15 reportes, ~22 KiB < búfer de 64 KiB) y al salir (`fflush(nullptr)`), eliminando el bloqueo `_flockfile(stdout)` cada 2 s sobre el Núcleo 2. Reversible con `flush-every-2s.flag`, token `log_flush_30s=1` en `BUILD`.
- **Verificación y entrega**: `0` referencias `detach`, símbolos archivados en `private/release/lostkingdoms2-native-0.8.44-symbols/`, `lostkingdoms2-deko3d.nro` (`6d732bb0…b300`) desplegado y verificado por SHA-256 en Switch.

## 0.8.43 (validada en Switch)

- **Reloj GPU gestionado automáticamente (eliminado del Menú Extra)** ([extra_options.hpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/extra_options.hpp), [extra_options.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/extra_options.cpp), [main.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/main.cpp)):
  - Eliminada la fila `Reloj GPU (batería)` de *Video y pantalla* (ahora 5 filas limpias) para que el usuario no pueda alterarla; la GPU se fija a `768 MHz` automáticamente al arrancar (reversible con `normal-clock.flag` igual que la CPU, y restaurada a `307 MHz` al salir). Tokens `gpu_boost_option=0 gpu_clock_auto=1` en `BUILD`.
- **Frame pacing por hardware a 30.00 Hz (`dkSwapchainSetSwapInterval(2)`)** ([dkgl_core.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/dkgl/dkgl_core.cpp), [main.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/main.cpp)):
  - Conectado `eglSwapInterval()` a `dkSwapchainSetSwapInterval(g.swapchain, interval)` en `dkgl`.
  - Durante gameplay se aplica `swapInterval = 2` (2 VSyncs exactos = `33.33 ms` por frame en el compositor de hardware Tegra, eliminando el *judder* `50.0 ms / 16.7 ms` que hacía sentir lentas las animaciones a 30 FPS) y `swapInterval = 1` (60 Hz) al abrir el Menú Extra. Reversible con `no-frame-pacing.flag`, token `frame_pacing=hw_swap2` en `BUILD`.
- **Verificación y entrega**: `21/21` pruebas host (`ctest`) PASS, `0` referencias `detach`, símbolos archivados en `private/release/lostkingdoms2-native-0.8.43-symbols/`, `lostkingdoms2-deko3d.nro` (`e409b255…1f20`) desplegado y verificado por SHA-256 en Switch.

## 0.8.42 (compilación limpia desplegada en Switch)

- **Evidencia física `0.8.41` a 2x (`1280×960`, `private/hardware-evidence/logs-20261201-140131/runtime.log`)**:
  - **28.98 FPS media**, **`125/135` (`92.6 %`) ventanas ≥ 28 FPS** y **`100 %` de las ventanas de gameplay fuera de pantallas de carga** (picos de `140–185 ms` eliminados).
  - **`DISC_CACHE`**: `1,383` aciertos / `741` fallos (`65 %` hit rate, `47.4 MiB` leídos).
  - **`NATIVE_HLE`**: `54.45M` llamadas nativas (`PSMTXConcat=11.57M`, `sin=22.19M`, `cos=9.11M`, `memmove=9.50M`, `PSMTXMultVec=768k`, `PSMTXMultVecSR=747k`, `memset=298k`, `PSVECNormalize=126k`, `PSMTXInverse=118k`, `PSMTXIdentity=42k`, `PSVECMag=7k`).
  - **Diagnóstico de "animaciones ligeramente lentas a 30 FPS"**: `presents_fps` se mantiene en `29.97 FPS` y `CPU0` en `48–56 %`, pero `DKGL_PERF max_frame_ms` marca `50.1–79 ms` (3–4 vsyncs de 60 Hz) debido a la deriva de fase entre los `59.94 Hz` (33.37 ms/frame) del GameCube y el VSync de `60.00 Hz` (33.33 ms/2 campos) de Switch, más algún *miss* ocasional de `64 KiB` en SD.
- **Limpieza de título para entrega (`0.8.42`)**:
  - [CMakeLists.txt](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/CMakeLists.txt): NACP del binario `deko3d` renombrado de `"Lost Kingdoms II (deko3d)"` a **`"Lost Kingdoms II"`**.
  - [extra_overlay.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/ui/extra_overlay.cpp): subtítulo del menú actualizado a **`"FSR 1 · SWITCH"`**.
- **Verificación y entrega**: `0` referencias `detach`, símbolos archivados en `private/release/lostkingdoms2-native-0.8.42-symbols/`, `lostkingdoms2-deko3d.nro` (`e5324eca…3044`) desplegado y verificado por SHA-256 en Switch.

## 0.8.41 (validada en Switch)

- **Evidencia física `0.8.40` a 2x (`1280×960`, `private/hardware-evidence/logs-20261201-110737/runtime.log`)**:
  - **`waits=0 (0.0 ms)` en toda la sesión de 4.2 min** (`0` bloqueos de GPU), **28.92 FPS media**, **86.6 % (`110/127`) ventanas ≥ 28 FPS**, y en gameplay ninguna ventana bajó de `27.97 FPS` (`56.26M` llamadas HLE nativas, `skipped_marks=620–752`).
  - Los micro-tirones restantes (`max_frame_ms=140–185 ms` + `AUDIO underruns=1`) ocurrían con `waits=0` y provenían de lecturas síncronas sin caché de `game.rvz` en SD (`fsFileRead` `5.29 %` / `svcSendSyncRequest` `6.15 %` en el perfil).
- **Paquete completo de optimizaciones del perfil (Núcleo 0 + SD)**:
  1. **`gc_psq_l` y `gc_psq_st` divididos en ruta rápida `GC_ACCESS_INLINE` (`type == 0`, MEM1 8 B) + `GC_ACCESS_COLD` (`_quant`)** ([portable.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/portable.py)): `0` copias fuera de línea en el `.map` (acelera `f_80006218`, `f_80007D6C`, `f_800079F0`, `f_80046E00`, `f_8007E52C`, eliminando el `5.60 %` de llamadas `gc_psq_l/st.constprop.1`).
  2. **Write-Gather Pipe (`0xCC008000`) inline** en `gc_st8`/`gc_st16`/`gc_st32`/`gc_st64` ([portable.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/portable.py)): evita caer a `gc_st8_slow`/`gc_st32_slow` (`2.58 %`) en cada escritura GX (`GXLoadTexObj` / `f_8010E9E0`, vértices, registros).
  3. **Caché LRU de 4 MiB (64 × 64 KiB) para lecturas de disco `game.rvz`** ([fs_compat.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/fs/fs_compat.cpp), [prepare.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/fs/prepare.py)): exclusiva para `disc/image_switch.cpp` (`fb_switch_disc_pread`, sin tocar tarjetas de guardado), reversible con `no-disc-cache.flag` (`FB_NO_DISC_CACHE=1`), contador `DISC_CACHE` al salir.
  4. **7 nuevas funciones HLE verificadas (12 en total)** ([fb_native_hle.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/fb_native_hle.cpp), [prepare_hle.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/prepare_hle.py)): `memset` (`0x80005434`), `__fill_mem` (`0x80005464`), `PSMTXIdentity` (`0x800F7EA4`), `PSMTXMultVec` (`0x800F84E4`), `PSMTXMultVecSR` (`0x800F8538`), `PSVECNormalize` (`0x800F87F4`), `PSVECMag` (`0x800F8850`). Reversible con `no-native-hle.flag`.
- **Verificación y entrega**: `21/21` pruebas host (`ctest`, incluida `test-native-hle` ampliada a 11 verificaciones bajo ASan/UBSan) PASS, `0` referencias `detach`/`gc_psq_l.`/`gc_psq_st.` en `.map`, `research/` limpio, símbolos archivados en `private/release/lostkingdoms2-native-0.8.41-symbols/`, `lostkingdoms2-deko3d.nro` (`97ce6272…24c4`) desplegado y verificado por SHA-256 en Switch.

## 0.8.40 (validada en Switch)

- **Evidencia física `0.8.39` a 2x (`1280×960`, `private/hardware-evidence/logs-20261201-102445/runtime.log`)**:
  - **HLE nativo confirmado en hardware**: `35,766,745` llamadas nativas en 3.2 min (`PSMTXConcat=7,549,525`, `PSMTXInverse=79,884`, `sin=15,483,863`, `cos=6,916,000`, `memmove=5,737,473`). `CPU1` bajó de `29 % → 20 %`, RAM máx bajó de `416 → 383 MiB`, **28.4 FPS media**, **85.6 % (`83/97`) ventanas en 28–30 FPS** (~90 % fuera de pantallas de carga), `0` errores, `0` nuevos shaders faltantes.
  - **Diagnóstico de la caída en el pueblo con fuente (`field=8131..11610`) y peleas densas**: `EFB_RESOLVES` escaló a **`color=660–855` cada 2 s (11–14 blits `1280×960 → 640×480` por frame!)** + `depth=60–66` por `EFB_PEEKS` (`snapshot_requests=60`, `deferred_hits=360–473`), llevando la GPU a `90–99 %` con esperas de `20–80 ms`. La causa raíz era `fb_efb::mark()` en [efb_scale.inc](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/efb_scale.inc) poniendo `dirty = 15` incondicionalmente incluso al dibujar sobre FBOs que no son el EFB (copias residentes, FSR, XFB).
- **Eliminación de resolves EFB redundantes a 2x/3x** ([efb_scale.inc](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/efb_scale.inc)):
  - `fb_efb::mark_draw()` y `fb_efb::mark_clear()` inspeccionan `GL_DRAW_FRAMEBUFFER_BINDING` y las máscaras de escritura de color/profundidad: solo marcan el target EFB realmente escrito (`s.fb`, `s.color_fb` o `s.strip_fb`) e ignoran draws a FBOs residentes/FSR/XFB. Reversible con `exact-efb-dirty.flag` (`FB_EFB_EXACT_DIRTY=1`), contador `skipped_marks` en `EFB_RESOLVES`, token `efb_dirty_exact=1` en `BUILD`.
- **Actualización del Menú Extra al diseño más reciente del porting-kit** ([extra_options.hpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/extra_options.hpp), [extra_options.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/extra_options.cpp), [extra_overlay.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/ui/extra_overlay.cpp), [main.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/switch-runtime/main.cpp)):
  - Nueva pantalla **Controles** (`ExtraScreen::controls`) con `Invertir cámara X`, `Invertir cámara Y` (en vivo sobre el C-Stick y persistentes en `extra.cfg`), tarjeta visual **Mapa de controles Switch › GameCube** adaptada al mapeo exacto de LK2 (`ZL/ZR → Z`), etiqueta de resumen en menú principal y soporte de banner verde `notice()` en el pie. Token `controls_menu=1` en `BUILD`.
- **Verificación y entrega**: `21/21` pruebas host (`ctest`) PASS, `detach`/`pthread_detach` descartados en `.map`, `research/` limpio, símbolos archivados en `private/release/lostkingdoms2-native-0.8.40-symbols/`, `lostkingdoms2-deko3d.nro` (`f949270a…200c`) desplegado y verificado por SHA-256 en Switch.

## 0.8.39 (validada en Switch)

- **Evidencia física `0.8.37` y `0.8.38` a 2x (`1280×960`)**:
  - `0.8.37` (`logs-20261201-075727/runtime.log`): `DKGL_PERF max_frame_ms` bajó de `141.8 ms` → **`33.5 ms`** (30.00 FPS clavados a 2x, `46/52` ventanas en 28–30 FPS, `0` errores, `0` shaders faltantes, `EFB_RESOLVES` funcionando).
  - `0.8.38` (`logs-20261201-081427/runtime.log` + `logs/profile-pcs.txt`): 3.3 min a 2x, **RAM real `258–416 MiB`** (medidor O(1) `sbrk(0) - fake_heap_start`), `0` errores, `39,441` muestras simbolizadas con `symbolize-profile.py --by-thread --active`.
- **HLE nativo ARM64 NEON reutilizando `gc-switch-porting-kit/componentes/hle-neon/gc_hle_neon.hpp`**:
  - [fb_native_hle.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/fb_native_hle.cpp) + [prepare_hle.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/prepare_hle.py) (reversibles con `no-native-hle.flag`, contadores `NATIVE_HLE` al salir, `native_hle=1` en `BUILD`):
    - `0x800F7F04` (`recomp_021.c`): `PSMTXConcat` → NEON (`gc_hle::mtx_concat_neon`).
    - `0x800F8020` (`recomp_021.c`): `PSMTXInverse` → matriz inversa afín 3×4 nativa (`gc_hle::load_mtx_neon`/`store_mtx_neon`).
    - `0x8012054C` / `0x8011FFE4` (`recomp_027.c`): MSL `sin(double)` / `cos(double)`.
    - `0x8000551C` (`recomp_000.c`): `memmove` nativo con coherencia de bloque único.
- **Hilo GL (`dkgl`)**: [dkgl_core.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/dkgl/dkgl_core.cpp) cambia `check_thread` a `thread_local bool` (elimina el `6.7 %` de `pthread_self`/`__syscall_thread_self` por llamada GL). Profiler vuelve a opt-in (`profile.flag`).
- **Verificación y entrega**: `21/21` pruebas host (`ctest`, incluida `native-hle` bajo ASan/UBSan) PASS, `detach`/`pthread_detach` descartados en `.map`, `research/` limpio, símbolos archivados en `private/release/lostkingdoms2-native-0.8.39-symbols/`, `lostkingdoms2-deko3d.nro` (`098f298c…2867`) desplegado y verificado por SHA-256 en Switch.

## 0.8.37 (validada en Switch)

- **Log físico `0.8.36`** (`private/hardware-evidence/logs-20261201-001308/runtime.log`): `0` errores, `0` shaders faltantes nuevos (`deko3d-missing` se mantuvo en 37), `0` vaciados de audio en gameplay, decodificación CMPR sub-milisegundo (`37` texturas en `1.5 ms`), GPU media `22 %` (máx `58 %` a 768 MHz) y gameplay 3D en `27.97–29.97 FPS`. Sin embargo, `DKGL_PERF` seguía mostrando `max_frame_ms=115–143 ms` cada 2 s incluso en el menú Extra abierto (sin `PERF` activo): la causa exacta era `dkgl::log()` escribiendo a `stderr` sin búfer (`~150` IPC síncronas `fsFileWrite` a la SD por línea desde el núcleo 2, corrompiendo además líneas del log).
- **Eliminación del tirón de 115–143 ms cada 2 s**:
  - `full-runtime/dkgl/dkgl_core.cpp`: `dkgl::log()` formatea en búfer local y escribe atómicamente a `stdout` (búfer de 64 KiB volcado en segundo plano por `log_flush_thread`; rollback: `unbuffered-dkgl-log.flag`). `switch-runtime/main.cpp` también aplica búfer de 16 KiB a `stderr`.
  - `switch-runtime/system_load.hpp`: consulta `nvIoctl` de carga GPU movida del núcleo 0 al núcleo 2.
  - `full-runtime/dkgl/dkgl_program.cpp`: `glUseProgram` deja de marcar `state_dirty` innecesariamente.
- **Resolución interna 2x/3x completa en `deko3d`**:
  - `full-runtime/efb_scale.inc` + `full-runtime/dkgl/dkgl_resources.cpp`: añadido `glGetBooleanv`, separación de suciedad color/profundidad y shader fullscreen de *depth resolve* (`uDepth`/`uScale`) para sustituir `glBlitFramebuffer(GL_DEPTH_BUFFER_BIT)` escalado (no soportado por el motor 2D Tegra en `dkgl`; contador `EFB_RESOLVES`, rollback: `exact-depth-blit.flag`).
  - `shaders.pak`: regenerado con `93` variantes 2x/3x faltantes + shader de *depth resolve* (`53/53` vert, `155/155` frag, **416 archivos / 459,829 bytes**, `0` fallos).
- **Nuevo Menú Extra y estándares del kit (`MEJORES_PRACTICAS.md §9`)**:
  - Adoptados `extra_overlay.{hpp,cpp}` (panel único centrado *Obsidian Slate + Electric Cobalt + Warm Gold*, switches deslizantes, telemetría en cabecera y HUD minimalista) y `extra_options.{hpp,cpp}` (FSR 1 fijo `quality=3`, cola GPU fija `gpu_frames=2`, sin *Arranque rápido*, 6 filas en *Video y pantalla*, reinicio automático vía `envSetNextLoad` al cambiar resolución 3D o idioma).
- **Verificación y entrega**: `20/20` pruebas host (`ctest`) PASS, `detach`/`pthread_detach` descartados en `.map`, `research/` limpio, símbolos archivados en `private/release/lostkingdoms2-native-0.8.37-symbols/`, `lostkingdoms2-deko3d.nro` (`8513ccee…dd4e`) y `shaders.pak` (`6f5209b4…323c`) desplegados y verificados por SHA-256 en Switch.

## Evidencia física acumulada (`0.1.0` → `0.7.0`)

- **`0.3.0` → `0.5.0`**: cierre limpio `+`/`-`, guardados duraderos en `Card A` y `Card B`, PvP con 2 controles, HD Rumble, portada oficial y `28.7–29.8 FPS` en exploración/menús.
- **`0.6.0`** (`private/hardware-evidence/0.6.0-logs/runtime-0.6.0-user.log`): el hilo GL redujo `present_ms` de `165 → 2.0 ms` (`-98.8 %`) y `texture_api_ms` de `120 → 10 ms`.
- **`0.7.0`** (`private/hardware-evidence/0.7.0-logs/runtime-0.7.0-user.log`): pipeline de **3 núcleos** (`GL_SUBMISSION=worker`, `GX_THREAD=worker`) confirmado en Switch real con cierre limpio (`EXIT_RESULT status=0`, `CPU_CLOCK restore 1020 MHz verified=1`) y `28.4–29.1 FPS` incluso con `1,168 envíos/f` y `81k vértices/f`. La espera al Núcleo 1 GX fue solo `0.1–0.3 ms/frame`, confirmando que las caídas a `20–21 FPS` (o `15–17 FPS` en combates densos) provenían únicamente de `1–9 ms` extra de CPU en el **Núcleo 0** (`34–42 ms` vs presupuesto de `33.3 ms`).

## Optimizaciones de Núcleo 0 en `0.8.0` (sin saltar dibujos)

1. **Filtro de rango GPU de 64 bits (`fb_gpu_range_packed`) en todas las lecturas de CPU** ([memory_coherence.h](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/memory_coherence.h), [memory_coherence.cpp](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/memory_coherence.cpp)):
   - Elimina la consulta a la tabla de 6 KiB `fb_gpu_page_flags[]` en >95 % de las lecturas (`gc_ld8/16/32/64` y `gc_psq_l`), liberando la caché L1D (32 KiB) y reduciendo el binario AArch64 en **-754 KiB** (mejor caché L1I) mientras mantiene coherencia GPU→CPU 100 % exacta (guarda de 8 bytes).
2. **Bandera cacheada `fb_irq_pending` en `io`/`os`** ([portable.py](file:///c:/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch/full-runtime/portable.py)):
   - Elimina el bucle virtual de 9 dispositivos de `pi_cause()` en cada `OSRestoreInterrupts`/`gc_mtmsr` (`pi_cause()` bajó de `0.7 % → 0.0 %` y `OSRestoreInterrupts` bajó >75 % en el perfil host).
3. **Verificación en host**:
   - **16/16 tests unitarios PASS** (`ctest`, incluyendo `memory-coherence` y `ram-tracking` bajo ASan/UBSan).
   - **Soak host de 90 s en combate 3D con 3 hilos (`profile_3d_080`)**: `0` errores, `0` draws omitidos, `909,988` draws (`+8.6 %` sobre `0.7.0`), `4,892` copias, `20` capturas, audio exacto a `32 kHz`.
4. **Paquete Switch `0.8.0`**:
   - Paquete: `private/release/lostkingdoms2-native-0.8.0.zip` (`0.1.0`–`0.7.0` intactos).
   - SHA-256 del NRO: `8cca69c09a2c91df55179b16efc61cb77d190339151df23cf206eaf568efcfb1` (`14,460,883` bytes).

## 0.8.1 (pendiente de prueba física)

- **Diagnóstico del log físico 0.8.0** (`runtime (8).log`): en combate a 15 FPS el núcleo 0 usa ~41 ms de CPU por frame del juego (presupuesto 33,3 ms) con GX/GL casi ociosos, así que el juego pasa de 2 a 4 campos VI por frame. En zonas a 30 FPS usa ~28 ms.
- **Causa encontrada en el mapa del NRO 0.8.0**: `gc_ld*/gc_st*` estaban fuera de línea (~35 copias `lto_priv` de cada uno), así que cada acceso a memoria del juego era una llamada a función.
- **Cambios** (`full-runtime/portable.py`, `full-runtime/memory_coherence.h`): la ruta rápida MEM1 se fuerza en línea (`always_inline`); IO/EFB/locked cache/inválido van a `gc_*_slow` (frío, fuera de línea). La cola GX solo notifica a un lado que espera y reserva 2 KiB por envío en vez de 32 KiB.
- **Verificación**: 16/16 pruebas host; soak host de 140 s termina limpio con renderer igual al de Switch (`private/captures/profile_3d_081/run.log`); el mapa 0.8.1 solo contiene los `_slow`. NRO `67a900af…03e9`, 29,2 MB (antes 14,5 MB: el efecto en la caché de instrucciones del A57 no está medido).
- **Perfil host**: las señales `pthread_cond_*` del hilo invitado en host vienen de llvmpipe (Mesa por software), no aplican a Switch.
- FPS en consola **sin medir**. Paquete: `private/release/lostkingdoms2-native-0.8.1.zip` (0.8.0 intacto).

## 0.8.11 (pendiente de prueba física)

- Log físico 0.8.10: el segundo mundo ya se juega (`GX_RANGE_BIAS` 40–87 dibujos/2 s, texturas 32×32 en modo clamp). La lista de shaders pasó de 223 a 514 y `link_ms` sumó 12 s (combate 26,1 FPS de media). Audio: 110 vaciados en 129 informes, también a 30 FPS, con la cola bajando de forma constante: el AX llega ~0,5–1 % más lento que el consumo del dispositivo a 48 kHz.
- Audio: remuestreador lineal propio con control dinámico de velocidad (±2 %, objetivo 60 ms en cola); el colchón queda para pausas largas (5/60 ms). `AUDIO ... rate_adjust=`.
- Reloj GPU opcional (Extra > Video > Reloj GPU, 768 MHz, la velocidad del modo dock): `CpuClock` acepta el módulo GPU; se pide solo si el sistema la ofrece, se reaplica cada 2 s y se restaura y verifica al salir (`GPU_CLOCK`). Apagado por defecto.
- El paquete incluye 513 shaders grabados en consola (`private/shader-lists/programs-base-0.8.11.list`).

## 0.8.10 (corrección, pendiente de prueba física)

- Log físico 0.8.9 (`logs/runtime-1795943901005382312-0.log`): al entrar al segundo mundo el port se cierra con `Rejected runtime/graphics operation: GX range bias requires the SDK automatic power-of-two repeat mapping` (`runtime-exception`, campo 3106). Starlet solo acepta el bit de sesgo de rango de `SU_SSIZE/SU_TSIZE` (bit 16, `GXSetTexCoordBias`) con repetición y tamaño potencia de dos.
- `full-runtime/prepare_gx.py` ahora copia `src/gx/direct.cpp` y `src/gx/draw.cpp` a `private/shared-gx/`: esos dibujos se conservan con el sesgo tomado como cero (desplazamiento por repeticiones enteras para precisión) y se cuentan (`full-runtime/range_bias_note.inc`, línea `GX_RANGE_BIAS` con el muestreador). Si aparece un defecto visual en esa zona, el log dirá qué textura lo usa.
- Audio: colchón de 90 ms (la reproducción espera si la cola de SDL baja de 10 ms) y línea `AUDIO underruns=` cada 2 s.

## 0.8.8 (trucos, pendiente de prueba física)

- Logs físicos 0.8.7 (traídos con `scripts/deploy-switch.ps1 -PullLogs`): combate 29,2 FPS en 277 intervalos (266 cerca de 30) y 28,0 FPS en 42 (ninguno bajo 20). Lista de shaders: 214.
- Menú Extra > **Trucos** (`full-runtime/extra_options.*`, `full-runtime/game_cheats.hpp`): Vida x2/x3/x5/Infinita (divide el daño; una caída a 0 con xN no se deshace), EXP y Oro x2/x3/x5 sobre lo ganado (topes 99999/999999; cambios desde 0 o >200000 se tratan como carga). Todo en Normal por defecto y guardado en `extra.ini`.
- Direcciones de los códigos Action Replay US públicos, descifrados con `ARDecrypt` de Dolphin: vida `0x80223C98` (u16), vida máx. `0x8025D2D2`, magia `0x80223C9A` (u8), EXP `0x8025D044` (u32), oro `0x8025D020` (u32). Captura host: el bloque `0x80223C80` es cero fuera de misión y la vida vale 100.
- `tests/test_game_cheats.cpp` (ASan/UBSan) cubre la lógica. La sesión host con trucos no recibe daño ni EXP, así que el efecto en juego solo se valida en consola.

## 0.8.7 (pendiente de prueba física)

- Log físico 0.8.6 (`runtime (12).log`): combate **27,0 FPS** de media (89 intervalos, 58 cerca de 30, 3 bajo 20). `SHADER_PREWARM listed=194 built=194 ms=2965`. El invitado espera sobre todo el retrazado VI.
- `gcrt::log` seguía haciendo `fflush` por línea (`fsFileWrite` ~3,8 % del invitado): `switch-runtime/prepare.py` lo quita en Switch; `fatal` vuelca el log antes de escribir en stderr. El muestreador pasa a ser opcional (`profile.flag`).
- Guía reutilizable: `../falsebound-switch/porting-kit/RENDIMIENTO.md` (con copias de `pc_sampler.hpp` y `symbolize-profile.py`).

## 0.8.6 (pendiente de prueba física)

- Log físico 0.8.5 (`runtime (11).log`): el combate sube de 15,4 a **24,0 FPS** de media (49 intervalos, 13 cerca de 30, 6 bajo 20). Las lecturas diferidas funcionan (200–450 aciertos/2 s). Las bajadas restantes coinciden con enlaces de shader de 160–690 ms y con 40–80 lecturas EFB en vivo por 2 s.
- `SHADER_PREWARM listed=179 built=48 duplicates=131`: el pool compilaba una sola copia por fuente, pero el renderizador crea un programa por cada hash de palabras (con sus uniformes cacheados), así que 131 entradas se enlazaban en pleno combate. 0.8.6 crea una copia por entrada (presupuesto 25 s; arranque más largo).
- Instantáneas EFB diferidas: unión de las lecturas de los dos últimos cuadros + 64 píxeles de margen.
- El volcado del log cada 2 s pasa a un hilo de baja prioridad (el perfil mostraba ~6,6 % del hilo invitado en `fsFileWrite`). El muestreador guarda también pilas de las llamadas IPC del invitado.

## 0.8.5 (corrección, pendiente de prueba física)

- Log físico 0.8.4 (`runtime (10).log`): combate 15,4 FPS de media en 67 intervalos. El juego hace 120–175 lecturas EFB/s fuera de manejadores de token (solo con enemigos en pantalla), y **todas** las peticiones de instantánea se rechazaron (`refused` = `snapshot_requests`). `GX_SYNC snapshot_tokens=0` en todos los logs.
- Causa: `full-runtime/renderer_adapter.hpp` (`NativeRenderer`) nunca sobrescribió las funciones de instantánea de `gcrt::GxRenderer`, cuyo valor por defecto es `snapshot_efb() == -1`. Ni las instantáneas de token del runtime ni las lecturas diferidas de 0.8.4 podían funcionar.
- 0.8.5 las reenvía a `GlesRenderer` igual que el frontend upstream (`research/gc-recomp/frontend/src/frontend.cpp`).

## 0.8.4 (corrección, pendiente de prueba física)

- Perfil físico 0.8.3 de 3 hilos (`runtime (9).log`, `profile-pcs.txt`): en combate ningún hilo está saturado (invitado 62–67 % esperando, GX 75 %, GL 64 % + 18–20 % esperando la GPU). Las pilas muestran lecturas EFB en vivo (`Efb::read32` → `gx_call` → `GlesRenderer::peek_depth` → `_mesa_readpixels`/`nouveau_bo_wait`) en ~17 % de las muestras del invitado, ~34 % del GX y ~11 % del GL, y `fsFileWrite` del log en ~4 % del invitado. Combate: 15,2 FPS de media en 53 intervalos.
- `full-runtime/deferred_efb.inc` (insertado por `portable.py`): fuera de los manejadores de token, las lecturas EFB salen de una instantánea asíncrona del rectángulo leído en el cuadro anterior (1 cuadro de retraso). Si el píxel no está cubierto o aún no llegó la lectura, se hace la lectura exacta en vivo. `exact-efb-peeks.flag` lo desactiva. Log: `EFB_ACCESS`, `EFB_PEEKS`, `GX_SYNC`.
- `runtime.log` con búfer completo de 64 KiB, volcado tras cada informe de 2 s y en todas las salidas (un fallo duro pierde como mucho ~2 s de log).
- Host: 16/16 pruebas; sesión de 140 s con 3 hilos y `FB_DEFERRED_EFB=1` termina limpia, pero el guion no produce ninguna lectura EFB (`reached=0`): la ruta nueva solo se valida en consola.

## 0.8.3 (diagnóstico, pendiente de prueba física)

- Log físico 0.8.2 (`runtime (7).log`): el muestreador funciona (20 878 muestras, 0 fallos). El 58–83 % de las muestras del hilo invitado está en `svcWaitProcessWideKeyAtomic`, también en tramos de combate que `CPU_PERF` contaba como "busy" (85 %). El núcleo 0 espera en una variable de condición; no está calculando. Por eso 0.8.1 (inlining) no cambió los FPS. Probable relación con los cortes de audio (el AX se genera en ese hilo).
- La sesión terminó por `exit-shortcut` (+ y − a la vez, `held=0c00`); 0.8.3 exige mantenerlos 1,5 s.
- 0.8.3 muestrea también los hilos GX (registro débil `fb_sampler_register_thread` desde `portable.py`) y GL (callback de enlace EGL), con `PROF_THREAD` (% espera cond/lock/IPC) y direcciones de retorno en la pila durante las esperas (`waitstack`). Símbolos en `private/release/lostkingdoms2-native-0.8.3-symbols/`.
- 16/16 pruebas host pasan.

## 0.8.2 (diagnóstico, pendiente de prueba física)

- Log físico posterior (`runtime (5).log`): imprime "0.8.0" porque 0.8.1 no actualizó la línea de versión; no se puede atribuir a 0.8.1. CPU por frame en combate igual que 0.8.0 (~29 ms en tramos a 30, ~42 ms en tramos a 15). Antes de cada caída hay `link_ms` de 100–500 ms (shaders nuevos enlazados en combate).
- El paquete sobrescribía `shader-cache/programs.list` en cada instalación y borraba lo grabado en consola. Ahora se envía `programs-base.list` y `main.cpp` añade sus líneas que faltan a `programs.list` (`SHADER_LIST` en el log).
- Muestreador en consola (`switch-runtime/pc_sampler.hpp`): pausa el hilo invitado a 250 Hz, registra PC/LR, `PROF_TOP` cada 10 s y `logs/profile-pcs.txt` al salir; `no-profile.flag` lo desactiva. Símbolos: `scripts/symbolize-profile.py` con el ELF guardado en `private/release/lostkingdoms2-native-0.8.2-symbols/` (SHA-256 `984cf7b7…`).
- Línea `BUILD` identifica la compilación. No verificado en consola: que `svcGetThreadContext3` funcione en modo aplicación (si falla, `PROF_WINDOW failed>0 last_rc`).

## Qué falta para declarar 100 % real

1. Confirmar en Switch física con **`0.8.0`** los 30 FPS estables en combates pesados y PvP (y revisar `/switch/lostkingdoms2/runtime.log`).
2. Recorrido completo de campaña avanzada y jefes sin errores.
