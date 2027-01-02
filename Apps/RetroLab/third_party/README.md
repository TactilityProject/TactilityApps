# Vendored emulator cores

Only the cores that the package compiles are vendored here. The rest of Retro-Go (targets,
drivers, launcher, fonts, tools and the shared `rg_*` framework) is not used and not included.

| Directory | Upstream | License | Notes |
|-----------|----------|---------|-------|
| `walnut/` | [Walnut-CGB](https://github.com/Mr-PauI/Walnut-CGB) + its `examples/sdl2/minigb_apu` | MIT (`walnut/LICENSE`, `walnut/minigb_apu/LICENSE`) | Game Boy / Game Boy Color, MiniGB APU |
| `nofrendo/` | Retro-Go `retro-core/components/nofrendo` | LGPL-2.0-only (`nofrendo/COPYING.LGPL-2.0.txt`), converted to GPL-3.0-only | NES / Famicom |
| `smsplus-gx/` | [SMS Plus GX](https://github.com/libretro/smsplus-gx), commit `ebb3fe198834b655162aed6a58cba270ff3de508` | Core GPL-2.0-or-later (`COPYING`), Z80 + MAME PSG BSD-3-Clause (`LICENSE-BSD-3-Clause.txt`), YM2413 GPL-2.0-or-later | Sega Master System / Game Gear / SG-1000 |
| `pokemini/` | [PokeMini libretro](https://github.com/libretro/PokeMini), commit `132111b76343559860532a1ccc094f93f1ed5650` | GPL-3.0-or-later (`LICENSE`) | Pokemon Mini |
| `gpsp/` | [ashkan89/retro-go](https://github.com/ashkan89/retro-go) `gbsp/components/gpsp`, commit `b0b5b5924e7ddfca313099b0d2614d1eda0d22ec` | GPL-3.0-or-later integration (`gpsp/COPYING`), gpSP core GPL-2.0-or-later (`gpsp/core/COPYING`), open BIOS GPL-2.0-or-later | Game Boy Advance; RV32 JIT on ESP32-P4 and ESP32-S31 (ESP32-S3 placeholder only) |
| `espectrum/` | [EremusOne/ESPectrum](https://github.com/EremusOne/ESPectrum), commit `5b11980e6b06dd0cc535bef8e1546e21cbf35ddc` | GPL-3.0-or-later (`espectrum/LICENSE`); JLS Z80 GPL-3 | Instruction-stepped Z80 and Spectrum 48K machine emulation for `retro-zx` |
| `opense-basic/` | [OpenSE BASIC](https://zxdesign.itch.io/opense) 3.2.1; Debian source package `1:3.2.1-1`, source archive SHA-256 `8c95276a1fd986e6a6c8853c6080ad9a8a1dec32aa4eb09f48543f4b1857461c` | GPL-2.0-or-later selected from upstream dual license (`COPYRIGHT.debian`, `COPYING.GPL-2.0.txt`) | Free replacement 48K ROM, assembled into the app; user `48.rom` overrides it |

## Game Boy / Game Boy Color: Walnut-CGB

Upstream: <https://github.com/Mr-PauI/Walnut-CGB>, commit
`a42c186917516cc9c80515ceae1121600a071628` (2026-08-17, version 1.2.4).
Copied: `walnut_cgb.h`, `version.all`, `LICENSE`, and the `minigb_apu` example
(`minigb_apu.c`, `minigb_apu.h`, `LICENSE`).

Local edits:
- `walnut_cgb.h` has a `struct gb_s;` forward declaration before the helper prototypes so the
  header also builds with newer GCC C rules, and an optional `WALNUT_GB_DIRECT_CALLBACKS` block
  (`retro-gb` defines it) that lets the adapter's ROM/cart callbacks be called directly instead
  of through `gb_s` function pointers.
- Backported two upstream fixes created after the pinned commit (Walnut PRs #7 and #8):
  MBC2 keeps its built-in 512x4-bit cartridge RAM enabled, and MBC5+RUMBLE carts
  (types 0x1D/0x1E) get cartridge RAM/saves with the rumble bit excluded from the RAM bank
  number. Rumble itself is not wired to hardware.
`retro-gb` builds it with `-std=gnu11 -O3 -fjump-tables` and uses the Walnut dual-fetch path,
MiniGB APU at 22,050 Hz, native RGB565 output, RTC and battery saves.

## NES: nofrendo

Upstream: <https://github.com/ducalex/retro-go>, `retro-core/components/nofrendo`, commit
`4ced120669750ca7228fd0414211430c1d923166` (2026-12-16).
Copied: the top-level C sources and headers, `nes/`, `mappers/`, `CREDITS`, and the upstream
tree's `COPYING`. The LGPL-2.0 license text for the core is in
`nofrendo/COPYING.LGPL-2.0.txt`. `docs/`, `tests/` and the ESP-IDF component CMake files were
left out.

Local portability edit: `nofrendo/nes/utils.h` only defines `IRAM_ATTR` when it is not already
defined. Without that, including the core header next to ESP-IDF/Tactility headers redefines
ESP-IDF's `IRAM_ATTR`. `RETRO_GO` is left undefined so nofrendo uses its built-in `#else`
logging path and needs no Retro-Go `rg_*` symbols; the adapter and `Apps/RetroLab/common` supply
the rest.

### License conversion

Nofrendo's source headers grant the GNU Library General Public License version 2 (LGPL-2.0).
Section 3 of that license permits converting a copy to the ordinary GNU GPL and explicitly
allows specifying a newer GPL version ("If a newer version than version 2 of the ordinary GNU
General Public License has appeared, then you can specify that version instead if you wish").
The package as a whole, including the nofrendo core as linked here, is therefore conveyed
under **GPL-3.0-only** (see `Apps/RetroLab/LICENSE`), with nofrendo's original notices and the
LGPL-2.0 text preserved. The source is available from this repository and the upstream commit
above.

## Sega Master System / Game Gear: SMS Plus GX

Upstream: <https://github.com/libretro/smsplus-gx>, commit
`ebb3fe198834b655162aed6a58cba270ff3de508` (2026-11-23). Copied the minimal core:
`source/{loadrom,memz80,pio,render,sms,state,system,tms,vdp}.{c,h}`, `config.h`, `hvc.h`,
`shared.h`, `cpu_cores/z80/` (BSD-3-Clause), `sound/{sound,fmintf,ym2413}.{c,h}` and
`sound/mame_sn76489/sn76489.{c,h}` (BSD-3-Clause), plus `COPYING`, `docs/MIT_license.txt`,
`docs/contributors.txt` and `LICENSE-BSD-3-Clause.txt`. The libretro port, zip/miniz support,
NTSC filter, scale2x/scalers and desktop text/audio backends are not included.

License notes:
- Main SMS Plus GX sources are GPL-2.0-or-later, compatible with this GPL-3.0-only package.
- The current libretro Z80 core is BSD-3-Clause. Do not replace it with older forks (some carry
  non-commercial freeware terms).
- The PSG is the MAME SN76489 implementation (BSD-3-Clause) via `-DMAME_PSG`. The tree's
  `maxim_sn76489` has no explicit license header and `crabemu_sn76489` is GPL-2.0-only, so neither
  is vendored.
- `ym2413.c`/`ym2413.h` and `fmintf.c` are GPL-2.0-or-later (used for optional Mark III FM).

Local edits:
- `source/sound/mame_sn76489/sn76489.h`: added the BSD-3-Clause notice and fixed the
  `SN76489_Write` declaration spelling so the `MAME_PSG` build links against `sound.c`.
- `source/sound/mame_sn76489/sn76489.c`: fixed the Sega PSG initialization to use
  `m_sega_style_psg=1` for SMS/GG (and the matching register-0/period rule), so the Sega reset
  state/last register are right; converted the output to centered bipolar samples instead of the
  original unipolar DC-offset signal; replaced integer-truncated tick counts with Q16.16 fixed-point
  counters for accurate pitch; restore RNG/output state on noise-register writes; and emit mono
  samples on both left/right channels (SMS Plus GX always supplies separate L/R buffers).
- `source/sound/sound.c`: clamped the mixed sample to int16 (instead of wrapping) and added a mild
  one-pole ~10 kHz output low-pass at 44.1 kHz to reduce square-edge aliasing/hiss.
- `source/render.c`: sprite evaluation compares against the hardware V counter (`vc`) instead of the
  raw scanline number. The raw line counter wraps mod 256 at line 261 (to 5), which matched Y=0
  sprites on line 0 and left a stray sprite row above the HUD at the top of the next frame (visible
  in some SMS titles).
- `source/state.c`: Z80 save states now omit runtime code/table pointers (`cc_*`, IRQ callback)
  when writing and restore the current runtime pointers on load, so states are safe across
  sessions instead of storing stale addresses.
- `source/sound/fmintf.c`: restoring FM register context no longer unconditionally marks the
  YM2413 as active; an all-zero (PSG-only) state keeps `isfm_used` cleared, avoiding a large
  per-frame FM synthesis slowdown after loading a state.
- Nofrendo `nes/state.c` is compiled into `retro-nes` for NES save states (added a sanity bound on
  block count during load).
- Adapter glue lives in `retro-sega/`: minimal `smsplus.h` (sets 44,100 Hz and video constants) and
  an empty `sound_output.h` replace the libretro port headers; `sega_core.c` provides `option`,
  `system_manage_sram()` (32 KiB SRAM load/save), RGB565 viewport copy/stretch, input mapping and
  audio handoff. `MAME_PSG`, `USE_Z80`, `NOZIP_SUPPORT` and `LSB_FIRST` are set in the app CMake
  config.
- The adapter maps SMS/GG button 1/2 as B/A (matching Retro-Go and libretro), SMS Start to Pause,
  and Game Gear Start to the Start button. Both systems output a 256x192 frame; Game Gear's
  160x144 viewport is stretched to 4:3 (the original GG LCD was not square-pixel, matching the
  Analogue Pocket's 4:3 GG mode).

## Pokemon Mini: PokeMini

Upstream: <https://github.com/libretro/PokeMini>, commit
`132111b76343559860532a1ccc094f93f1ed5650` (v0.60-era libretro port by JustBurn).
Copied: `source/` (CPU, PRC, LCD, timers, IO, audio and hardware emulation),
`resource/PokeMini_ColorPal.{c,h}`, `freebios/freebios.{c,h}` (FreeBIOS, so no BIOS file is
needed), `LICENSE`, and the subset of `libretro-common` listed in upstream
`build/Makefile.common` (headers plus compat/file/stream/string/time/vfs sources). The libretro
frontend (`libretro/`) is not copied; `retro-pokemini` implements the platform bindings directly.

Local edits:
- `libretro-common/vfs/vfs_implementation.c`: `fseeko`/`ftello` replaced with `fseek`/`ftell`
  because Tactility's ELF loader does not export the wide-offset stdio symbols.
- `retro-pokemini` compiles PokeMini with `-DPERFORMANCE` (direct PRC access, 64-cycle sync
  chunks) and `-D__LIBRETRO__`, uses generated PSG audio instead of DirectPWM, and replaces the
  libretro video spec with a 240x160 (2.5x) nearest-neighbour blit centered in a 256x192 frame.
  The native 72 Hz timing is presented at 60 Hz via PokeMini's 6-frames-per-5-output-frames
  scheme. The adapter makes external allocations for ROM data, wraps PokeMini's state stream in
  an `RPM1` header for atomic quick states, and stores the 8 KiB EEPROM as an atomic `.srm`.

## Game Boy Advance: gpSP

Upstream: <https://github.com/ashkan89/retro-go>, `gbsp/components/gpsp` at commit
`b0b5b5924e7ddfca313099b0d2614d1eda0d22ec` (2026-12-21). That integration vendors
[midworld/gpsp-esp32](https://github.com/midworld/gpsp-esp32)'s RV32 JIT for ESP32-P4 and
adapts the libretro gpSP frontend to run it.

Copied: `gpsp/core/` (the libretro gpSP core, P4 `riscv/` JIT, open replacement BIOS source and
data, and the used `libretro-common` sources) and the integration's `gpsp/COPYING` (GPL-3.0).
Upstream history and tests are not included. The core is GPL-2.0-or-later; the ESP32 integration
and new JIT code are GPL-3.0-or-later, so this package conveys the combined work under
GPL-3.0-only with the original notices preserved.

Local edits:
- `retro-gba/` supplies the Tactility HAL frontend instead of Retro-Go's `rg_*` frontend:
  240x160 RGB565 output, 32,768 Hz stereo audio, battery SRAM, the four common pause-menu
  save-state slots, optional `gba_bios.bin` under the app's `bios/` user directory (the
  built-in open BIOS is used when absent), and an executable-memory provider for the RV32 JIT on ESP32-P4 and ESP32-S31.
- `core/riscv/rv32_thumb_ram_helper.S`, `rv32_arm_io.S`, `rv32_thumb_ram_store.S`: replaced
  absolute `lui %hi(symbol)` addressing with PC-relative `lla` (and adjusted offsets) so the
  RV32 JIT assembly links into Tactility's position-independent app ELF. This is a portability
  change only; loaded addresses and generated code semantics are unchanged.
- `core/libretro/libretro-common/vfs/vfs_implementation.c`: `fseeko`/`ftello` replaced with
  `fseek`/`ftell` because Tactility's ELF loader does not export the wide-offset stdio symbols.
- `core/cpu.cc`: the check of the cartridge header logo before booting the BIOS compares a hash, so
  no logo data is included.
- `core/gpsp_config.h`: skip the ESP-IDF attribute header when preprocessing assembly
  (`__ASSEMBLER__`), because `rv32_thumb_exit_shared.S` includes it and IDF 6.1's
  `esp_attr.h` pulls C typedefs the assembler cannot parse.
- Core speedups, checked against the unmodified core (same input, video and audio compared):
  - `core/main.c`, `core/sound.c`, `core/sound.h`: overflows of a sound timer only end the CPU
    time slice when one starts a FIFO DMA; the samples in between are mixed in one go. Timers
    with an IRQ or a cascade still get a slice per overflow.
  - `core/video.cc`: alpha blending is skipped on lines where the layers to blend are
    transparent, and blended or brightened pixels reuse the result of an equal neighbour.
  - `core/cpu_threaded.c`: a store to RAM that is still marked as code but has no live native
    code clears the mark, so stack memory that once held a routine becomes fast again. Reviving
    dormant code sets the mark again.
  - `core/riscv/rv32_block_runtime.cc`: counts code writes in profiling builds.
- Profiling builds: `RETROLAB_GBA_PROFILE=1` (or `2` for hot code and renderer details) in the
  environment when configuring `retro-gba` logs where the time of each GBA frame goes.
- The P4 and S31 builds keep the proven base + RVC JIT ISA: newer Zba/Zbb/Zbs/Zcb selectors stay
  disabled (some P4 boards trap on them). JIT caches grow lazily up to 2 MiB each, and gpSP
  falls back to the interpreter when executable PSRAM is unavailable.
- `retro-gba/` calls `gpsp_screen_set_buffer()` before each frame so on async presenters
  (Tab5's hardware-framebuffer path) gpSP renders straight into the HAL's double-buffered output
  slot, removing the 75 KiB core-to-slot copy per frame (~1.8 ms -> ~0.3 ms present); it
  restores the private buffer before deinit because gpSP frees its current screen buffer there.
  HAL output slots carry 1 KiB trailing padding for gpSP's 161st row.
- P4 ROM-cache budget: the frontend leaves a 3 MiB reserve and allocates up to 14 MiB of
  cartridge cache on a clean Tab5 boot, so 16 MiB cartridges keep 14/16 MiB resident and only
  page the rest from SD. To free enough PSRAM for save states and JIT growth, the core's
  rendered-sample ring is 16K entries (64 KiB instead of 256 KiB; savestate load masks saved
  ring indices) and the RV32 RAM-code unit tables use 256 KiB copies and 32768 refs (saving
  704 KiB of BSS). The P4 core/runtime builds with `-O3`; the session task runs at priority 12.
- `retro-gba/` drives gpSP's built-in frameskip dynamically: when rendered frames average over
  80% of the frame period it enables `fixed_interval`/1 (skipping PPU rendering on alternate
  frames so CPU/audio hold 60 fps), releasing the unused HAL slot through
  `rg_hal_discard_frame()`; below 70% for two seconds full-rate rendering resumes. The GBA loop
  also snaps its frame deadline when behind instead of accumulating catch-up debt, so a fast
  frame never bursts audio submissions into the ring.
- GBA reports its wall-clock frame interval to the HAL via `rg_hal_audio_set_rate_scale()`:
  full-speed play uses the exact nominal 32.768 kHz -> 44.1 kHz step, and only sustained
  slowdowns (>45 frames below 95% and smoothed with hysteresis) stretch audio continuously.
- ESP32-S3 gpSP support is dropped: `retro-gba` on S3 is a tiny placeholder binary so the single
  cross-platform manifest/package stays valid; the launcher hides the GBA tab and folder on S3.

## ZX Spectrum 48K: ESPectrum / JLS Z80

Upstream: <https://github.com/EremusOne/ESPectrum>, commit
`5b11980e6b06dd0cc535bef8e1546e21cbf35ddc` (2026-12-27). The ESPectrum machine code is
GPL-3.0-or-later; its JLS Z80 implementation identifies GPL-3.0. Both can be conveyed with
Retro Lab's GPL-3.0-only package. The upstream license text is copied to `espectrum/LICENSE`.

Copied: `src/Z80_JLS.cpp` and `include/Z80_JLS/{z80.h,z80operations.h}`. The emulator uses the
ESPectrum JLS instruction-stepped Z80 and 48K timing model. Retro Lab supplies the machine memory
map, 48K contention, ULA framebuffer decode, keyboard matrix, Kempston port and beeper. TAP and
standard-speed TZX `0x10` data blocks use the ROM `LD-BYTES` routine at `0x0556`; pause blocks
`0x20` are skipped. The core stores tape bytes once in an external-memory-preferred buffer and
tracks block offsets. It types `LOAD ""` through the keyboard matrix. OpenSE receives letters;
Sinclair ROMs receive the `J` keyword chord.

Local edits:
- `include/Z80_JLS/z80operations.h`: guard the ESP-IDF `esp_attr.h` include with
  `ESP_PLATFORM`; when `RETROLAB_ZX_NO_IRAM_ATTR` is set, undefine and blank `IRAM_ATTR` for the
  Tactility module loader. The ZX component sets this definition.
- `src/Z80_JLS.cpp`: parenthesize an upstream mixed `&&`/`||` condition for the SDK warning
  settings. Disabled upstream tape load/save trap code and its unused compatibility stubs were
  removed.
- `retro-zx/main/Source/compat/`: provide the machine interface headers still required by the
  Z80 translation unit.
- `retro-zx/main/Source/zx_core.cpp`: connect instruction, memory and I/O callbacks to Retro Lab.
  It supports 48K `.z80` v1 and `.sna` snapshots, TAP, standard-speed TZX and BASIC autostart.
  Machine RAM/ROM and tape data use external-memory-preferred allocations. A session path selects
  the sibling `48.rom`; ZX BASIC receives its ROM folder. OpenSE BASIC is the fallback. The core
  renders 256x192 RGB565, batches audio advancement per timing call and uses a 16-color palette.
  Shift+Enter taps CAPS SHIFT+SYMBOL SHIFT for two frames and stays latched until release. Gamepad
  and touch controls feed Kempston; the T-Deck trackball button opens the menu after a long-press.

## ZX Spectrum replacement ROM: OpenSE BASIC

OpenSE BASIC 3.2.1 was retrieved from Debian source package `opense-basic` version
`1:3.2.1-1`; the Debian copyright file records ZX Design and Media as the upstream source and
Nine Tiles Networks Ltd and Source Solutions, Inc. as copyright holders. The upstream files are
dual licensed `GPL-2+ or CC-BY-SA-3`; this package selects GPL-2.0-or-later. Debian's source
archive is pinned by SHA-256
`8c95276a1fd986e6a6c8853c6080ad9a8a1dec32aa4eb09f48543f4b1857461c` (published MD5
`b610983fd5dea97151710281863c52b7`). The generated 16 KiB ROM matches Debian's build check,
MD5 `17a4560020e02e5ea82b1eecc53f4282`.

Vendored: `seBasic321.asm`, upstream `README`, Debian `COPYRIGHT`, and the GPL-2 license text.
The ROM shipped in `retro-zx/main/Resources/opense_48k.rom` is generated with Pasmo using
`pasmo seBasic321.asm opense.rom`; `retro-zx/main/Tools/embed_rom.py` embeds it into the app at
build time. No Amstrad/Sinclair ROM bytes are included.

## Credits

Thanks to Matthew Conte and contributors for nofrendo, to Chris Smith and Source Solutions for
OpenSE BASIC, to Alex Duval and contributors for
Retro-Go (which provided the nofrendo snapshot and inspired the presentation/audio
design), to Mr-Paul for Walnut-CGB, to Mahyar Koshkouei and contributors for Peanut-GB and
MiniGB, to Charles MacDonald, Eke-Eke, the libretro SMS Plus GX contributors, Juergen Buchmueller
and the MAME team for SMS Plus GX and its BSD Z80/SN76489 components, to JustBurn and
contributors for PokeMini.
