# Lost Kingdoms II (`GR2E52`) — Native Nintendo Switch Port

**English** · [Español](#español)

A native Nintendo Switch port (homebrew, `hbmenu`) of **Lost Kingdoms II** for GameCube
(USA, rev0, `GR2E52`). It is built by **static recompilation**: the game's PowerPC code is translated
to C and compiled for the Switch's ARM64 CPU. Graphics run through **deko3d**, the Switch's native GPU
API, with all shaders compiled ahead of time on PC, so there is no shader stutter.

**Current version: 0.8.45.** Every game feature works on real hardware:

- Boot, full campaign and 3D gameplay at 30 FPS. Measured on console at 2x: 29.1 FPS average.
- Native THP cutscenes, AX audio at 32 kHz, real saves in Memory Card A and B.
- Versus mode with two controllers, HD Rumble, and a Spanish translation.
- An internal resolution of 1x, 2x or 3x with FSR 1 upscaling.
- An **Extra menu** (press `-`) for video, controls, saves, cheats and language.

> This repository contains **no game data and no Nintendo code**. You need your own legally
> dumped copy of the game. The ROM, extracted files, translated C, builds and logs live in `private/`,
> which Git ignores.

---

## 1. Play it (install on Switch)

You need:
- a Switch running custom firmware (Atmosphère) with `hbmenu`;
- your own dump of the game: *Lost Kingdoms II (USA)*, rev0, `.rvz` format;
- the release files: `lostkingdoms2-deko3d.nro` and the `deko3d/` folder containing `shaders.pak`.

Steps:
1. On the microSD card, create the folder `/switch/lostkingdoms2/`.
2. Copy `lostkingdoms2-deko3d.nro` into that folder.
3. Copy the `deko3d/` folder (with `shaders.pak`) into it as well.
4. Copy your game dump into it and rename it `game.rvz`.

   The result:
   ```
   /switch/lostkingdoms2/
   ├── lostkingdoms2-deko3d.nro
   ├── game.rvz
   └── deko3d/shaders.pak
   ```
5. Open `hbmenu` in **application mode**: hold `R` while launching an installed game. Applet or album
   mode does not have enough memory.
6. Start **Lost Kingdoms II**.

Controls inside the port:

| Button | Action |
|---|---|
| `-` | Open or close the Extra menu |
| `+` and `-` together | Quit cleanly (saves the logs) |

The port creates these next to the NRO:

| Folder | Contents |
|---|---|
| `runtime.log` | Log of the current session (archived into `logs/` at the next start) |
| `saves/` | Memory card saves (`saves/USA/Card A`, plus `saves/backups`) |
| `extra.ini` | Extra menu settings |
| `imports/` | `.gci` saves to import from the Extra menu |

## 2. The Extra menu

| Section | Options |
|---|---|
| **Video & display** | Performance overlay (No / FPS / FPS + CPU/GPU/RAM), 3D resolution (1x/2x/3x, restarts the game), aspect ratio, anisotropic filter, HD Rumble |
| **Controls** | Invert camera X / Y |
| **Saves** | Import a `.gci` from `/switch/lostkingdoms2/imports/` |
| **Cheats** | Less damage (up to infinite health), EXP multiplier, gold multiplier |
| **Language** | English / Spanish (restarts) |

Options that need a restart show **Apply and restart**. The port restarts by itself.

### Troubleshooting flags

To turn off one optimization without a new build, create an empty file in `/switch/lostkingdoms2/`.
These are for debugging only; normal players do not need them.

| File | Effect |
|---|---|
| `normal-clock.flag` | Do not raise CPU/GPU clocks |
| `no-frame-pacing.flag` | Turn off the hardware 30 Hz frame pacing |
| `no-native-hle.flag` | Use the game's own math/memset code instead of native ARM64 versions |
| `no-disc-cache.flag` | Turn off the 4 MiB read cache for `game.rvz` |
| `full-efb-resolve.flag` | Resolve the whole EFB instead of sub-rectangles |
| `flush-every-2s.flag` | Write the log every 2 s (old behaviour) |

---

## 3. Build it yourself

### 3.1 Requirements

| Tool | Used for |
|---|---|
| Windows 10/11 + Python 3.10+ | Analysis, preparation and packaging scripts |
| MSVC Build Tools 2022 | Building the `gcrecomp` translator (`tools/build-gcrecomp.ps1`) |
| WSL Ubuntu 24.04 + CMake + GCC | Host build and tests |
| devkitPro (devkitA64, libnx, `switch-sdl2`, `switch-mesa`, deko3d, `uam`) installed in WSL at `/opt/devkitpro` | Switch build |
| DBI with the "Run MTP responder" option | Uploading to the console over USB (optional) |

### 3.2 Get the pinned upstream sources

The upstream projects are not stored in this repository. Download them at their pinned revisions
into `research/`:

```powershell
powershell -ExecutionPolicy Bypass -File porting-kit/bootstrap.ps1
powershell -ExecutionPolicy Bypass -File tools/build-gcrecomp.ps1
```

This fetches `gc-recomp`, Starlet, Dolphin AX and the rest at the revisions listed in
[THIRD_PARTY.md](THIRD_PARTY.md). It then builds `tools/bin/gcrecomp.exe` and checks it against
`tools/gcrecomp.lock.json`. You also need `tools/bin/dtk.exe`, decomp-toolkit v1.9.1, which must match
`tools/dtk.lock.json`.

> Never edit `research/`. Every change goes through a `prepare*.py` script, which writes adapted copies
> into `private/`.

### 3.3 Extract and check the game

1. Extract your disc with `dtk` so that the executable ends up at `private/disc/sys/main.dol`.
2. Generate the symbol list at `private/analysis/symbols.txt`.
3. Run the preflight:
   ```powershell
   python scripts/analyze.py
   ```
   The scripts refuse to continue unless the DOL matches the hash in `config/game.json` (see
   [Input verification](#6-input-verification)).

### 3.4 Translate PowerPC → C

```powershell
python full-runtime/prepare.py
```

This runs `gcrecomp` over `main.dol` using the hooks in [full-runtime/game.cfg](full-runtime/game.cfg).
It writes the C sources to `private/full-runtime/game/` and a report to `translation.txt`. The expected
result is 3,652 functions, 0 invalid instructions and 1 unresolved call (a retained debug vector).

### 3.5 Host build and tests (WSL)

```bash
bash scripts/build-portable-host.sh
```

This builds a PC version of the runtime and runs the whole test suite with `ctest`. All 21 tests must
pass. Output goes to `private/portable-runtime/`, and the results go to `tests.log`.

### 3.6 Switch build (WSL)

```bash
bash scripts/build-full-switch.sh                  # Mesa NRO + shared runtime
bash tools/scripts-deko3d/dkbuild.sh               # deko3d NRO (the release build)
```

The NROs are written to `private/switch-runtime/`. The release build is `lostkingdoms2-deko3d.nro`.

### 3.7 Shader pack (deko3d)

deko3d does not compile shaders on the console, so every shader the game uses is compiled on PC with
`uam` and packed into `shaders.pak`:

```bash
bash tools/scripts-deko3d/pack4.sh
```

This reads the shader census in `private/deko3d-poc/` and writes the pak.
If a shader is ever missing on console:
1. The log prints `missing precompiled shader`, and the shader's source is saved in `deko3d-missing/`
   on the SD card.
2. Pull those sources with `tools/scripts-deko3d/pull_missing.ps1`.
3. Rebuild the pak and upload it again.

Details: [docs/DEKO3D.md](docs/DEKO3D.md).

### 3.8 Package and upload

```powershell
python scripts/package-native.py --version 0.8.45
```

This checks the NRO (segments, NACP and hashes) and writes
`private/release/lostkingdoms2-native-<version>.zip`. Each package needs a **new version number**;
existing packages are never overwritten.

To upload over USB, run *Run MTP responder* in DBI on the Switch, then run the command below.
`subir-a-switch.cmd` (double-click) does the same and also pulls the logs.

```powershell
powershell -ExecutionPolicy Bypass -File scripts/deploy-switch.ps1 -FromBuild -NroPath private\switch-runtime\lostkingdoms2-deko3d.nro -NroName lostkingdoms2-deko3d.nro -ExtraDir private\deko3d-poc\pak -ExtraTarget deko3d
```

The script checks the uploaded NRO by SHA-256. To fetch the log of the latest session, run
`tools/scripts-deko3d/pull_runtime_log.ps1`. Crash reports are in `atmosphere/crash_reports/` and can
be symbolized with `aarch64-none-elf-addr2line -e private/switch-runtime/build/lostkingdoms2-deko3d.elf <offset>`.

---

## 4. Project layout

| Path | Contents |
|---|---|
| `config/` | `game.json` and `GR2E52.yml`: pinned hashes for the disc and the DOL |
| `full-runtime/` | Portable runtime: CPU/memory, GX→GLES renderer, EFB scaling, FSR 1, AX DSP audio, THP decoder, native HLE (ARM64 NEON), saves, Extra menu logic, and the `prepare*.py` adapters |
| `full-runtime/dkgl/` | **dkgl**, a GLES 3.1 + EGL layer on top of deko3d, used by the release build |
| `switch-runtime/` | Switch frontend: libnx/SDL2/EGL, file system and disc read cache, CPU/GPU clocks, Extra menu UI, NRO/NACP |
| `scripts/` | Build, capture, translation (Spanish text and font), packaging and deploy scripts |
| `tools/` | Tool locks, `gcrecomp` build script, deko3d helper scripts |
| `tests/` | Host tests run by `ctest` |
| `porting-kit/` | Reusable GameCube → Switch porting kit, and this game's profile |
| `docs/` | [ESTADO.md](docs/ESTADO.md) (full version history), [HANDOFF.md](docs/HANDOFF.md), [DEKO3D.md](docs/DEKO3D.md) |
| `private/` | **Ignored by Git**: ROM, extracted files, translated C, builds, logs and releases |

## 5. How it works (short version)

1. **CPU:** `gcrecomp` translates each PowerPC function in `main.dol` to C, and the result is compiled
   for ARM64. Hot SDK functions (matrix math, `sin`/`cos`, `memmove`, `memset` and others) are
   replaced with native NEON versions. Each one was verified against the original and can be reverted
   with a flag.
2. **Graphics:** GX commands are turned into GLES 3.1 calls, which dkgl sends to deko3d. The EFB is
   rendered at 1x to 3x, then upscaled with FSR 1. Presentation is locked to 30 Hz by the hardware
   swap interval.
3. **Audio:** the game's AX DSP microcode (`0x4e8a8b21`) is emulated with a mixer adapted from Dolphin.
4. **Disc and saves:** `game.rvz` is read directly, with a 4 MiB LRU cache. Memory cards are files
   on the SD card.

## 6. Input verification

- **Title:** `LOST KINGDOMS II` (USA, Disc 1, Revision 0)
- **Redump SHA-1:** `83eaa46670081b0782dd3920ef2c8c4f3c5a859d` (CRC32 `116d9c73`)
- **`main.dol` SHA-256:** `603a4259d77aba8634301e71830450952f68a5262f5873dcfa7586692e193390`
  (1,503,488 bytes, entry `0x80003140`)
- **Static translation:** 3,652 functions, 336,844 instructions, 0 invalid, 1 unresolved
  (`0x00000060`, debug exception vector, retained without a stub).
- **SDK hooks**, verified from the real PPC instructions ([full-runtime/game.cfg](full-runtime/game.cfg)):
  - `0x800F39EC` → `OSSaveContext`
  - `0x800F3A6C` → `OSLoadContext`
  - `0x800F52D4` → `RealMode`, as a no-op
- **AX DSP microcode** ([full-runtime/ax/ax.cpp](full-runtime/ax/ax.cpp)): at `0x8016D080` in
  `main.dol`, 6,624 bytes. Dolphin hash `0x4e8a8b21`; local FNV-1a hash `0x64bc6168`.

## 7. Credits and licences

See [THIRD_PARTY.md](THIRD_PARTY.md). The project builds on:
- gc-recomp and Starlet (GPL-3.0);
- Dolphin's AX code (GPL-2.0-or-later);
- decomp-toolkit;
- Zstandard;
- libnx, devkitPro and deko3d;
- Roboto and font8x8.

The THP decoder is also published on its own as
[gc-thp-decoder](https://github.com/bgabrielescobar/gc-thp-decoder).

Not affiliated with or endorsed by Nintendo or FromSoftware.

---

## Español

Port nativo para Nintendo Switch (homebrew, `hbmenu`) de **Lost Kingdoms II** de GameCube (USA, rev0,
`GR2E52`). Se hizo por **recompilación estática**: el código PowerPC del juego se traduce a C y se
compila para la CPU ARM64 de la Switch. Los gráficos usan **deko3d**, la API nativa de la GPU de la
Switch, con todos los shaders compilados de antemano en PC, así que no hay tirones por shaders.

**Versión actual: 0.8.45.** Todas las funciones del juego funcionan en consola real:
- arranque, campaña completa y gameplay 3D a 30 FPS (29.1 FPS de media medidos en consola a 2x);
- cinemáticas THP nativas, audio AX a 32 kHz y guardado real en Card A y B;
- modo Versus con 2 mandos, HD Rumble y traducción al español;
- resolución interna 1x/2x/3x con FSR 1;
- **menú Extra** (tecla `-`).

> Este repositorio **no contiene datos del juego ni código de Nintendo**. Necesitas tu propia copia
> legal del juego. La ROM, los archivos extraídos, el C traducido, las compilaciones y los logs están
> en `private/`, que Git ignora.

### 1. Jugar (instalar en Switch)

Necesitas:
- una Switch con Atmosphère y `hbmenu`;
- tu propio volcado *Lost Kingdoms II (USA)*, rev0, en formato `.rvz`;
- los archivos de la versión: `lostkingdoms2-deko3d.nro` y la carpeta `deko3d/` con `shaders.pak`.

Pasos:
1. En la microSD, crea la carpeta `/switch/lostkingdoms2/`.
2. Copia ahí `lostkingdoms2-deko3d.nro`.
3. Copia también la carpeta `deko3d/` (con `shaders.pak`).
4. Copia tu volcado del juego y renómbralo `game.rvz`.
5. Abre `hbmenu` en **modo aplicación**: mantén `R` al abrir un juego instalado. El modo applet o
   álbum no tiene memoria suficiente.
6. Inicia **Lost Kingdoms II**.

Controles del port:

| Botón | Acción |
|---|---|
| `-` | Abrir o cerrar el menú Extra |
| `+` y `-` juntos | Salir limpiamente (guarda los logs) |

Junto al NRO, el port crea:

| Carpeta | Contenido |
|---|---|
| `runtime.log` | Log de la sesión actual (se archiva en `logs/` al iniciar la siguiente) |
| `saves/` | Partidas guardadas (`saves/USA/Card A`, más `saves/backups`) |
| `extra.ini` | Ajustes del menú Extra |
| `imports/` | Partidas `.gci` para importar desde el menú Extra |

### 2. Menú Extra

| Sección | Opciones |
|---|---|
| **Video y pantalla** | Rendimiento en pantalla (No / FPS / FPS + CPU/GPU/RAM), Resolución 3D (1x/2x/3x, reinicia), relación de aspecto, filtro anisotrópico, vibración HD Rumble |
| **Controles** | Invertir cámara X / Y |
| **Partidas** | Importar un `.gci` desde `/switch/lostkingdoms2/imports/` |
| **Trucos** | Menos daño (hasta vida infinita), multiplicador de experiencia y de oro |
| **Idioma** | Español / English (reinicia) |

Las opciones que necesitan reinicio muestran **Aplicar y reiniciar**, y el port se reinicia solo.
Los archivos `.flag` de la tabla *Troubleshooting flags* (sección 2 en inglés) sirven solo para
diagnóstico: desactivan una optimización sin compilar de nuevo.

### 3. Compilarlo tú mismo (resumen)

Los comandos exactos están en la sección 3 en inglés.

1. **Requisitos:**
   - Windows con Python 3.10+ y MSVC Build Tools 2022;
   - WSL Ubuntu 24.04 con CMake;
   - devkitPro en `/opt/devkitpro`, con libnx, `switch-sdl2`, `switch-mesa`, deko3d y `uam`.
2. **Fuentes externas fijadas:**
   - `porting-kit/bootstrap.ps1` descarga gc-recomp, Starlet, Dolphin AX y el resto en `research/`;
   - `tools/build-gcrecomp.ps1` compila `tools/bin/gcrecomp.exe`;
   - también necesitas `tools/bin/dtk.exe`.
   - **Nunca edites `research/`**: los cambios pasan por los scripts `prepare*.py`, que escriben
     copias en `private/`.
3. **Extraer y verificar:**
   - con `dtk`, extrae el disco a `private/disc/` y genera `private/analysis/symbols.txt`;
   - ejecuta `python scripts/analyze.py`. Los scripts se niegan a seguir si el hash del DOL no
     coincide.
4. **Traducir:** `python full-runtime/prepare.py`. Debe dar 3,652 funciones, 0 instrucciones
   inválidas y 1 llamada sin resolver.
5. **Compilar y probar en PC:** `bash scripts/build-portable-host.sh`. Deben pasar las 21 pruebas.
6. **Compilar para Switch:**
   - `bash scripts/build-full-switch.sh`;
   - después `bash tools/scripts-deko3d/dkbuild.sh`, que produce `lostkingdoms2-deko3d.nro`.
7. **Paquete de shaders:**
   - `bash tools/scripts-deko3d/pack4.sh` genera `shaders.pak`.
   - Si falta un shader en consola, el log muestra `missing precompiled shader`.
   - En ese caso, trae las fuentes con `pull_missing.ps1` y regenera el paquete.
8. **Empaquetar:**
   - `python scripts/package-native.py --version X.Y.Z`;
   - cada paquete lleva una versión nueva y nunca se sobrescribe.
9. **Subir a la consola:**
   - en DBI, elige *Run MTP responder*;
   - ejecuta `scripts/deploy-switch.ps1` (ver el comando en inglés) o haz doble clic en
     `subir-a-switch.cmd`;
   - `tools/scripts-deko3d/pull_runtime_log.ps1` trae el log de la última sesión.

### 4. Estructura y documentación

- La tabla de la sección 4 (en inglés) describe cada carpeta.
- El historial completo, versión por versión, está en [docs/ESTADO.md](docs/ESTADO.md).
- Las notas técnicas de deko3d están en [docs/DEKO3D.md](docs/DEKO3D.md).
- El kit reutilizable para otros ports está en [porting-kit/](porting-kit/README.md).

Sin relación con Nintendo ni con FromSoftware, ni respaldo de ninguna de ellas.
