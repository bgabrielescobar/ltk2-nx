# Renderizador deko3d: prueba de concepto y plan

Objetivo: eliminar los tirones por compilar shaders y la espera al arrancar. Con Mesa en Switch no
se puede: no hay binarios de programa y los programas no se comparten entre contextos EGL (0.8.21–0.8.22).
El ubershader satura la GPU (0.8.30).

Referencia: SwitchWakerHD (Wind Waker HD, https://github.com/centollOS/SwitchWakerHD, MPL-2.0).
Dibuja con deko3d, compila con uam en un hilo aparte (~70 ms por shader, según su README), guarda
los binarios en la SD y puede precompilarlos todos en el PC.

## Fase 1: shaders del juego con uam (PC) — HECHA

- `scripts/deko3d_shaders.py`: convierte los shaders GLES 3.1 del renderizador a GLSL para uam.
  - Sube a `#version 460`.
  - Los uniforms sueltos del fragmento pasan a un bloque std140 (binding 4).
  - Los samplers van al binding N.
  - Los varyings tienen posiciones fijas por nombre, porque las etapas se compilan por separado.
- Resultado con la lista base de 0.8.29 (1397 entradas):
  - **48/48 shaders de vértice y 58/58 de fragmento compilan.** Media de 55 ms y 34 ms por shader
    en el PC, ~4,6 s en total.
  - Binarios .dksh: ~3,7 KB por vértice y ~1,2 KB por fragmento, ~250 KB en total.
  - Conclusión: todos los shaders conocidos pueden ir precompilados en el paquete. En la consola
    solo habría que cargarlos, sin compilar nada.

## Fase 2: NRO de prueba (`tools/deko3d-poc/`) — HECHA (consola, 2026-11-30)

Resultado (`private/deko3d-poc/console/lk2-deko3d-poc.log`):
- `SHADERS loaded=106 vertex=48 fragment=58 failed=0 code_bytes=252416 load_ms=71.67`
  → **72 ms** para todos los shaders del juego. Con Mesa, el precompilado de los mismos programas
  tarda 5,4 s (0.8.26), y con el ubershader 25 s.
- `FRAME gpu_and_submit_ms=1.64`: los 58 shaders de fragmento dibujados en 1,6 ms.
- 1 358 cuadros y salida limpia: ningún error de la GPU con los binarios de uam ni con el
  reparto de varyings y bloques.

Detalle del programa de prueba:

- Carga los 106 .dksh desde romfs y mide el tiempo.
- Dibuja cada shader de fragmento en una celda (10×6) con un vertex shader de prueba, una textura
  de prueba y un bloque GXFragment de prueba.
- Escribe `sdmc:/switch/lk2-deko3d-poc.log` con las líneas `SHADERS load_ms=`, `GRID cells=` y
  `FRAGMENT gpu_and_submit_ms=`.
- Para subirlo:
  `scripts/deploy-switch.ps1 -FromBuild -NroPath tools\deko3d-poc\lk2-deko3d-poc.nro -AppFolder lk2-deko3d-poc -NroName lk2-deko3d-poc.nro`
- Qué valida: que la consola acepta los binarios de uam, que el reparto de varyings y bloques
  funciona con los shaders reales, y cuánto tarda la carga (comparar con los 5–7 s del precompilado de Mesa).

## Tamaño del renderizador a portar

- `renderer.cpp`, `gles_direct.cpp` y `program_cache.cpp` suman ~7 500 líneas, con 118 funciones GL
  distintas y unas 1 300 llamadas.
- Las más usadas son:

  | Llamada | Usos | Llamada | Usos |
  |---|---|---|---|
  | `glBindFramebuffer` | 103 | `glReadPixels` | 32 |
  | `glPixelStorei` | 82 | `glBlitFramebuffer` | 22 |
  | `glBindBuffer` | 55 | `glCopyTexSubImage2D` | 13 |
  | `glTexParameteri` | 50 | sincronización con fences | 22 |
  | `glUniform*` | ~80 | | |

- Equivalentes en deko3d:

  | OpenGL | deko3d |
  |---|---|
  | framebuffers | `dkCmdBufBindRenderTarget` sobre DkImage |
  | blits y copias | `dkCmdBufBlitImage` / `dkCmdBufCopyImage` |
  | lecturas al CPU | `dkCmdBufCopyImageToBuffer` + `DkFence` |
  | uniforms | bloques en un búfer (sin `glUniform`) |
  | estados | `DkRasterizerState` / `DkColorState` / `DkDepthStencilState` / `DkBlendState` |
  | samplers | descriptores |
  | `glBufferData` | memblocks propios y un asignador |

## Fase 3: arquitectura decidida — "dkgl", GLES/EGL encima de deko3d

En vez de reescribir el renderizador de Starlet, una biblioteca propia (`full-runtime/dkgl/`)
implementa **solo** las funciones GLES 3.1 y EGL que usa la versión de Switch, sobre deko3d.

- Inventario: 122 funciones GL y 18 EGL, en el renderizador, el pool de programas, el presentador
  de `main.cpp` y el overlay Extra.
- Formatos: RGBA8 (casi todo), DEPTH_COMPONENT24 y R8.
- Ventajas:
  - Starlet, el overlay y el presentador no cambian.
  - Sirve a todos los ports que usan Starlet.
  - Se construye un segundo NRO (`lostkingdoms2-deko3d.nro`) enlazado con dkgl en lugar de Mesa,
    y así se comparan los dos en la misma consola.
- Shaders: `glLinkProgram` busca el par vértice+fragmento, por hash de la fuente, en un paquete
  precompilado en el PC (`scripts/deko3d_shaders.py` + uam). El paquete trae los .dksh y la
  reflexión de los uniforms sueltos (offsets std140) para emular `glGetUniformLocation`/`glUniform*`.
  - Un par desconocido se guarda en la SD (`deko3d-missing/`) y el enlace falla, así que el
    renderizador salta esos dibujos ("Shader rejected").
  - Esa lista vuelve al paquete, igual que hoy `programs.list`. Más adelante: uam en la consola,
    en un hilo aparte.
- Captura de fuentes: `lostkingdoms2-capture` con `FB_DUMP_SHADERS=<dir>` (`shader_dump.cpp`,
  `--wrap=glShaderSource`) guarda todas las fuentes que crea el renderizador.
- Modelo de objetos:
  - búfer = región de un memblock (huérfana en cada `glBufferData`, se libera por fence);
  - textura = DkImage + vista;
  - framebuffer = render targets;
  - VAO = DkVtxAttribState/DkVtxBufferState;
  - programa = dos DkShader + bloque de uniforms en un anillo por cuadro.
  - `glReadPixels` = copia a búfer + fence; `glBlitFramebuffer` = `dkCmdBufBlitImage`;
    `eglSwapBuffers` = present del swapchain sobre `nwindowGetDefault()`.

### Avance de la fase 3

- Captura de fuentes en el host (`FB_DUMP_SHADERS`, escala 1x y 2x): 66 fuentes, incluidas las fijas
  del renderizador (copias del EFB, presentación, profundidad, borrado).
- `scripts/deko3d_shaders.py census.glsl salida [más fuentes…]` genera el paquete:
  - los .dksh se nombran `<etapa>-<FNV-1a 64 de la fuente original>`;
  - `reflection.json` guarda los offsets std140 de los uniforms sueltos, el binding de cada sampler
    y una tabla única de varyings (las etapas se compilan por separado).
- **127/127 compilan** (52 de vértice y 75 de fragmento): los 106 del juego y los fijos del renderizador.
- Faltan los del overlay Extra (solo existen en Switch): llegarán por `deko3d-missing/` o del código.

## Fases siguientes (propuesta)

3. **Capa deko3d mínima** junto a la de GL. Primero solo la ruta "fast" de `gles_direct`, que es
   el 3D del juego: memblocks, anillo de búferes, descriptores de texturas y samplers, bloques de
   uniforms y estados. Las copias del EFB y la presentación siguen el diseño de `efb_scale.inc`.
4. **Shaders**: los .dksh precompilados van en el paquete. Los desconocidos se compilan con uam en
   la consola, en un hilo aparte, y sus dibujos se saltan unos cuadros mientras tanto. El resultado
   se guarda en la SD. Hace falta compilar uam para Switch, como hace SwitchWakerHD.
5. **Paridad**: comparar capturas del host GL contra la consola deko3d, escena por escena
   (logo, título, intro, combate, menús, Extra/overlay).
6. **Conmutador** `deko3d.flag` y luego la opción, como se hizo con las demás funciones de riesgo.

Estimación honesta: semanas, no días. Las fases 3 y 5 son el grueso. Riesgo principal: errores
visuales en las copias del EFB, las lecturas al CPU y el formato RGBA6.

## Console milestone (2026-11-30)

Gameplay is stable with deko3d at 1x and runs smoother than Mesa (no shader stutter).

Command list bugs found on hardware, in order:
1. Uniform blocks were bound at 256 bytes but allocated smaller, causing a page fault.
2. Unread vertex attribute locations were left zeroed (illegal).
3. The GPU fetched past the end of a command memory chunk: page fault exactly at `chunk_gpu + chunk_size`. A guard after each chunk fixed it.

Lessons for other ports:
- Log the GPU address of every memblock (`dkgl: memblock ...`) so a page fault address can be matched to its block.
- Leave mapped slack after command, buffer and ring memory.
