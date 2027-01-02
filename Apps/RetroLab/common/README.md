# Retro Lab HAL

Shared emulator-facing HAL for `Apps/RetroLab`. Cores only use `retrolab/hal.h` (framebuffer,
input bitmask, timing, audio, paths, logging). `hal_tactility.cpp` and its internal helpers
implement the backend on Tactility; the Linux target builds the same Tactility HAL sources.

## Sources

- `Include/retrolab/hal.h` — core-facing C API (session/display/input/audio/paths/logging).
- `Include/retrolab/menu.h` — shared pause/settings menu API.
- `Include/retrolab/settings.h` / `theme.h` — persisted settings keys and Retro Dusk palette.
- `RetroLab.cmake` — source/require lists and target finalization for every core binary.
- `Source/tactility/hal_tactility.cpp` — session task, display-path selection, public C API.
- `Source/tactility/hal_present_hwfb.cpp` — async hardware-framebuffer path for panels with
  their own frame buffers (Tab5): double-buffered PSRAM source slots, worker-side PPA scale +
  rotate into the panel buffer, optional CPU compose fallback.
- `Source/tactility/hal_present_direct.cpp` — async direct SPI band path (T-Deck Plus):
  double-buffered source slots, worker-side scaling/byte-order conversion into an internal DMA
  band, cached touch-overlay spans.
- `Source/tactility/hal_present_fallback.cpp` — software scale/rotate/letterbox presenter for
  other displays and Linux.
- `Source/tactility/hal_overlay.cpp` — touch overlay drawing (panel-margin, source-overlay and
  direct-span variants), including GBA L/R shoulder buttons when enabled by the core.
- `Source/tactility/hal_input.cpp` — keyboard/gamepad/touch/trackball polling, 12-button
  remapping, touch layout and hit testing, frame-coordinate mapping.
- `Source/tactility/hal_audio.cpp` — lock-free 8192-frame audio ring (32 KiB), integer
  resampler to 44.1 kHz, core-reported tempo scaling, codec stream task.
- `Source/tactility/menu.cpp` — direct-rendered shared pause/settings menu.
- `Source/tactility/settings.cpp` — shared `config.txt` persistence (including 12 bindings).

## Presentation paths

Selection in `rg_hal_init()`:

1. **Hardware framebuffer** (RGB565 panels with ≥2 frame buffers and an integer fit): the
   emulator renders into one of two PSRAM source slots via `rg_hal_acquire_frame()`; a core-0
   worker composes with PPA (or CPU) into the panel's own buffer, then flips it. Touch controls
   that overlap the game rect are composited into the source frame; margin controls are drawn
   into the panel buffers only on touch-state changes. Skipped frames can release their slot
   with `rg_hal_discard_frame()`.
2. **Direct SPI** (native-landscape RGB565 panels without own buffers): same acquire/source
   slot idea; worker scales (e.g. GB/GBC 1.5x) and byte-swaps into an internal band, pushes
   one full-width piece, and blends cached overlay spans there.
3. **Fallback software presenter**: scale/rotate/letterbox into an output buffer, used by
   Linux builds and unusual panel geometries.

The HAL never uses LVGL. `gfx::Surface`/font primitives from unmodified `Libraries/Gfx` are
used only for touch-overlay and menu drawing.

## Input

- 12 remappable actions: UP/DOWN/LEFT/RIGHT/A/B/X/Y/L/R/START/SELECT; defaults are
  W/S/A/D + Z/X/C/V/F/G + Enter/Backspace on keyboard and D-pad/South/East/West/North/LB/RB/
  Start/Back on gamepad. Mappings persist in the package-wide `config.txt`.
- `rg_hal_keyboard_keys()` exposes held raw keyboard codes, modifiers and a two-emulated-frame
  release latch for systems with a key matrix, such as ZX Spectrum. Existing action bindings remain
  the source for gamepad and touch; `rg_hal_controller_input()` exposes only gamepad and touch
  actions for systems whose keyboard bindings should not also drive a joystick port.
- ZX reads trackball directions and button level separately with `rg_hal_trackball_directions()`
  and `rg_hal_trackball_button_pressed()`.
- Menu shortcut: `Q`/Esc, gamepad Guide, or Back+Start; the combo is latched until both are
  released so release jitter cannot confirm the opened menu.
- Touch overlay: `SEL`/`STA` top-center, D-pad left, A/B right, `M` top-right; GBA adds L/R.
  Wide side margins place the clusters outside the frame; compact panels anchor them over the
  corners. All active touch devices are merged for multi-touch. Touch is polled every frame
  while the overlay is visible and every fourth frame while hidden; overlay auto-hides after
  ~3 s or immediately on keyboard/trackball/gamepad input.
- Menu mode suppresses game touch injection and uses direct menu-row taps in core coordinates.

## Audio

- Cores submit interleaved s16 frames to an 8192-frame lock-free ring (external RAM preferred).
- The audio task on core 0 opens the first ready `AUDIO_STREAM_TYPE` at 44,100 Hz (both Tab5's
  ES8388 and T-Deck's ES8311 native rate).
- Resampling is integer fixed-point linear interpolation:
  - 22.05 kHz (GB/GBC/NES) uses a fixed exact-2x path.
  - 44.1 kHz (SMS/GG/SG-1000, Pokemon Mini) bypasses resampling.
  - 32.768 kHz (GBA) uses `rg_hal_audio_set_rate_scale()` reported by the core from measured
    frame timing: exact nominal step at full speed, stretched smoothly during sustained
    slowdown, plus a ring-backlog guard. The 8192-frame ring absorbs brief jitter.
- Software volume/mute trim is applied in the audio task; Tactility's own system volume and
  codec mute also apply. Missing audio is non-fatal and retries without blocking emulation.

## Session and pacing

- `rg_hal_run_session()` runs the core loop on a dedicated task pinned to core 1 (priority 12
  on ESP targets); display workers and audio run on core 0.
- `rg_hal_delay_us()` sleeps in ticks and spins out the final ≤1.5 ms on ESP for accurate
  frame pacing.
- `rg_hal_acquire_frame()`/`rg_hal_present()` are optional; cores that support async paths
  render directly into HAL output slots. On async paths present never blocks the emulator; the
  worker drops a frame only if both slots are busy.

## Adding a core

1. Vendor the core under `Apps/RetroLab/third_party/<core>/` with its license and update
   `third_party/README.md`.
2. Add a hidden `app.N` entry in `manifest.properties` and create `<core-bin>/` with a
   `main/CMakeLists.txt` that includes `common/RetroLab.cmake`.
3. Write a small adapter: fill RGB565 (or render directly into `rg_hal_acquire_frame()`),
   map `RG_KEY_*` to guest buttons, submit audio, and call `rg_hal_present()`.
4. Add the folder/extension to the launcher's `scanRoms()`, `kFolderNames` and tab list.
