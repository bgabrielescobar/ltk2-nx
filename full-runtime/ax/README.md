# Strict GameCube AX adapter

This is a real command-list/voice mixer adapted from Dolphin, not a mailbox-only
startup workaround. It exposes `gcrt::create_falsebound_ax(DspApi&)` and is specific
to the identified GameCube AX revision (Dolphin HashEctor **07f88145**, local FNV-1a
**37d7cc37**). The identified 7,968-byte IRAM upload resides at game DOL virtual
address `0x80185220`; no game microcode bytes are included here.

## Source and build

Public upstream: https://github.com/dolphin-emu/dolphin

Pinned revision: `44a1e006d172b426c489581ee1c362b82438438d`.

Original source files: `Source/Core/Core/HW/DSPHLE/UCodes/AX.cpp`, `AX.h`,
`AXVoice.h`, `AXStructs.h`, and `Source/Core/Core/DSP/DSPAccelerator.{cpp,h}`.
Every original and adapted file hash is recorded in `source.lock.json`.
`prepare_sources.py` reproducibly generates the adaptations from the checkout in
`research/dolphin-ax`; original notices remain in the adapted files. The files
are **GPL-2.0-or-later**; see the included license and preserve source/license
obligations if distributing a larger build.

Compile `ax.cpp`, `DolphinAX.cpp`, `DSPAccelerator.cpp`, with C++20, `-fwrapv`,
`-fno-strict-aliasing`, include this directory and gc-recomp's `runtime/include`.
The only additional runtime symbol is
`gcrt::schedule_in(uint64_t,std::function<void()>)`, already present upstream.
`DspApi` supplies checked MRAM, ARAM and mailbox/interrupt delivery. No Dolphin
System, CPU emulator or frontend is linked. `shim.hpp` implements the narrow
host boundary, exact integer endian copies, bitfield extraction, saturation,
mail timing and explicit failure paths.

Factory integration belongs in the owning runtime: for FNV `0x37D7CC37`, return
`create_falsebound_ax(api)`. Do not use a JAudio model for this hash.

## Protocol implemented

- `start()` sends `DCD10000` (DSP_INIT), with an interrupt.
- CPU sends `BABE0000 | length_in_16bit_words`, then the big-endian command-list
  address. The list is read from checked MRAM, parsed and **actually processed**.
- Only after processing succeeds, `DCD10002` (DSP_YIELD) is scheduled with an
  interrupt after the upstream 2,500-DSP-cycle minimum delay (30,865 ns at
  81 MHz, rounded up).
- `CDD10003` (CONTINUE) permits another list and sends no acknowledgement.
- `CDD10000` (RESUME) sends `DCD10001` with an interrupt.
- Reset and new task uploads are **not integrated**: reset or the first upload
  parameter aborts explicitly. No fabricated completion is sent.

The port keeps Dolphin's genuine setup, main/aux mixing, linked PB processing,
ADPCM/PCM accelerator, resampling, envelope/volume ramps, low-pass filtering,
compressor and big-endian PCM output routines. It bounds command reads, command
chains, PB chains, MRAM/ARAM ranges and coefficient banks. Output is written to
the game's memory in AX R/L stereo order for the existing AI DMA path.

## Explicit limitations

- Polyphase resampling uses Dolphin's **free replacement coefficients** by default,
  generated mathematically by upstream and embedded after a pinned SHA-256 check.
  They approximate the original filter; they are not a console ROM dump. Source,
  hash and generation are recorded in `coefficients.lock.json` and reproduced by
  `prepare_coefficients.py`. `GCRT_DSP_COEF` may override them with a local
  **4,096-byte** file; its size is checked, but override contents are not authenticated.
- Command `08`, initial time delay and Dolby Pro 2 mixer mode abort. These are
  incomplete upstream features; this adapter does not silently skip them.
- Malformed/unknown commands and mail abort. FIFO timing is an HLE approximation
  from Dolphin, not cycle-exact DSP emulation.
- DSP task save/restore/reupload and savestates are absent.
- Passing synthetic tests does not establish this game's complete audio behavior.
  Runtime integration and actual game audio must still be observed.

## Verification

`bash full-runtime/ax/test.sh` builds and runs synthetic, non-game fixtures.
`FB_SANITIZE=1 bash full-runtime/ax/test.sh` enables ASan/UBSan. Both passed on
Ubuntu 24.04 with GCC 13.3.0:

- INIT with IRQ.
- Genuine SETUP/OUTPUT with known constant left/right buffers and big-endian
  stereo output in MRAM.
- No YIELD before the scheduled completion; YIELD afterward.
- CONTINUE has no ACK.
- A genuine linked-PB PCM16 voice produces **160 checked samples per channel**
  from ARAM through the accelerator, envelope and mixer.
- Invalid opcode, truncated command, unimplemented command08 and unexpected
  mail each terminate explicitly with SIGABRT.

These fixtures cover PCM16, not ADPCM, looping, resampling, filters, compressor
or arbitrary parameter-block updates. The original game must provide further
evidence for those paths.
