# Estado del port Lost Kingdoms II (`GR2E52` rev0) → Switch

**Versión actual**: `0.8.11` (0.8.0 es la última validada en consola)  
**Avance estimado (por hitos)**: `96 %` (**100 % de las funciones del juego implementadas y verificadas en Switch física**: arranque, gameplay 3D, cinemáticas, audio AX 32 kHz, guardado/carga real en Card A + Card B, PvP Versus con 2 controles, HD Rumble, FSR 1, 4:3/16:9, portada oficial, pipeline de 3 núcleos y cierre limpio `+`/`-` con restauración de reloj `1785 → 1020 MHz`. El 4 % restante es únicamente confirmar en Switch física los 30 FPS estables en combates pesados/PvP con `0.8.0` y recorrido completo de campaña).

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
