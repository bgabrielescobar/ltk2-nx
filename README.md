# Lost Kingdoms II (`GR2E52`) — Port Nativo a Nintendo Switch (hbmenu)

Port por recompilación estática de **Lost Kingdoms II (USA, rev0, `GR2E52`)** a Nintendo Switch (`hbmenu`, modo aplicación), construido sobre el kit reutilizable de [falsebound-switch](../falsebound-switch/porting-kit/README.md) con identificación independiente de hooks SDK y microcódigo DSP.

## Verificación de entrada (`GR2E52` rev0)

- **Título**: `LOST KINGDOMS II` (USA, Disc 1, Revision 0)
- **Redump SHA-1**: `83eaa46670081b0782dd3920ef2c8c4f3c5a859d` (CRC32 `116d9c73`)
- **`main.dol` SHA-256**: `603a4259d77aba8634301e71830450952f68a5262f5873dcfa7586692e193390` (`1,503,488` bytes, entry `0x80003140`)
- **Traducción estática (`gcrecomp`)**: `3,652` funciones, `336,844` instrucciones, `0` inválidas, `1` sin resolver (`0x00000060`, vector de excepción/debug retenido sin stub).
- **Hooks SDK verificados desde instrucciones PPC reales** ([full-runtime/game.cfg](full-runtime/game.cfg)):
  - `0x800F39EC` → `OSSaveContext` (`save_context`)
  - `0x800F3A6C` → `OSLoadContext`
  - `0x800F52D4` → `RealMode` (`Nop`, solo invocado por `__OSInitMemoryProtection` en `0x800F5328` y `0x800F5344`)
- **Microcódigo DSP AX verificado** ([full-runtime/ax/ax.cpp](full-runtime/ax/ax.cpp)):
  - Dirección en `main.dol`: `0x8016D080`, `6,624` bytes (`0x19E0`)
  - Dolphin `HashEctor`: `0x4e8a8b21` (`AXUCode` rev `0x4e8a8b21`, sin LPF)
  - FNV-1a local (`gc-recomp`): `0x64bc6168`

## Estructura del proyecto

- `config/` — `game.json` y `GR2E52.yml` (hashes fijados).
- `full-runtime/` — Runtime portable, adaptador GLES, coherencia de memoria, DSP AX `0x4e8a8b21`, reemplazo durable de archivos, menú Extra y arnés de captura en host.
- `switch-runtime/` — Frontend nativo libnx/SDL2/EGL/GLES3.1, adaptadores FS/EXI sin `pthread_detach`, reloj CPU restaurable, extensión NWindow y NRO/NACP.
- `scripts/` — Compilación en host (`build-portable-host.sh`), capturas (`capture-boot.sh`, `capture-gameplay.sh`), compilación Switch (`build-full-switch.sh`) y empaquetado verificado (`package-native.py`).
- `porting-kit/` — Kit reutilizable y perfil [GR2E52.json](porting-kit/profiles/GR2E52.json).
- `private/` — Ignorado por Git; contiene ROM, extracción, C traducido, compilaciones, capturas y paquetes `.zip`.

## Instalación en Switch

1. Copiar `switch/lostkingdoms2/lostkingdoms2-switch.nro` a la microSD en `/switch/lostkingdoms2/`.
2. Copiar el respaldo verificado `Lost Kingdoms II (USA).rvz` a `/switch/lostkingdoms2/game.rvz`.
3. Abrir `hbmenu` en **modo aplicación** (mantener `R` al abrir un juego instalado).
4. Iniciar **Lost Kingdoms II**. Pulsar `+` y `-` juntos para cerrar limpiamente; pulsar `-` para abrir el menú Extra.
