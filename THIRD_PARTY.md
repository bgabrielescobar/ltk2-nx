# Dependencias y referencias

El menú utiliza [font8x8 de Daniel Hepper](https://github.com/dhepper/font8x8),
de dominio público. Se conserva su cabecera de atribución en
`switch-runtime/ui/font8x8_basic.h`; el único cambio de datos es declarar el
arreglo `static constexpr unsigned char` para C++. Los puntos de referencia de
EXP USA proceden de [M1CR0H4CK3R](https://gamehacking.org/game/54847?hacker=M1CR0H4CK3R)
y se verificaron contra las instrucciones del DOL; los hooks propios multiplican
la recompensa completa y no ejecutan códigos Gecko ni interpretan instrucciones
provenientes de páginas web.

| Componente | Revisión | Uso local | Licencia indicada por upstream |
|---|---|---|---|
| [decomp-toolkit](https://github.com/encounter/decomp-toolkit) | v1.9.1 | Inspección y extracción de RVZ/DOL | MIT o Apache-2.0 |
| [gc-recomp](https://github.com/Producdevity/gc-recomp) | 5224b8cf0f3fb6611377ab9a3738c6388968d121 | Traductor C y runtime de CPU/dispositivos adaptado | GPL-3.0; conservar sus avisos |
| [Starlet](https://github.com/Producdevity/starlet) | 46e0dcd746d3d52cb914c0359209f33c73559b1c | GX/GLES, lectura RVZ, tarjetas y cabecera GQR | GPL-3.0; conservar sus avisos |
| [libnx](https://github.com/switchbrew/libnx) y devkitPro | SDK existente en WSL, devkitA64 GCC 16.1.0 | Compilación/enlace del prototipo completo y diagnósticos | Consultar licencias del SDK instalado |
| [Dolphin AX](https://github.com/dolphin-emu/dolphin) | 44a1e006d172b426c489581ee1c362b82438438d | Mixer/accelerator AX adaptados y coeficientes DSP de reemplazo libre | GPL-2.0-or-later; avisos/licencia en `full-runtime/ax/` |
| [Zstandard](https://github.com/facebook/zstd) | 794ea1b0afca0f020f4e57b6732332231fb23c70 | Descompresión RVZ de Starlet | BSD-3-Clause / GPL-2.0; conservar licencias upstream |
| [Roboto](https://github.com/googlefonts/roboto) (Regular, Medium) | v2 incluida en customtkinter | Atlas de la interfaz Extra generado por `scripts/make_ui_font.py` en `switch-runtime/ui/ui_font_atlas.h` | Apache-2.0 (https://www.apache.org/licenses/LICENSE-2.0), Copyright Google |
| [SIMDe](https://github.com/simd-everywhere/simde) | paquete Ubuntu 0.7.2-6 | Compatibilidad NEON de la referencia x86-64, no del NRO | MIT |

WWHD se utiliza como referencia arquitectónica; este proyecto no incorpora su runtime GX2/Cafe OS. Los checkouts de investigación, datos del juego, C traducido y binarios de prueba se conservan localmente bajo rutas excluidas del repositorio. Esta tabla documenta procedencia, no concede derechos sobre los datos o el código original del juego.
