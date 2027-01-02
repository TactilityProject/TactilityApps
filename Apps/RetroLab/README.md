# Retro Lab

Retro Lab is a direct-rendered retro emulator frontend and per-core emulator package for
[Tactility](https://tactility.net/). One package (`tactility.retrolab`) provides a launcher plus
independent hidden app binaries for each emulated system. No LVGL widgets are used while the
launcher or an emulator is on screen; LVGL is stopped for the session and restarted on exit.

Supported cores:

- **Game Boy / Game Boy Color**: [Walnut-CGB](https://github.com/Mr-PauI/Walnut-CGB) + MiniGB APU
  (MIT), DMG/CGB modes, RTC, battery saves.
- **NES**: nofrendo (Retro-Go snapshot; LGPL-2.0 converted to GPL-3.0 under LGPL-2.0 section 3),
  PAL 50 Hz and NTSC 60 Hz timing, battery saves.
- **Sega Master System / Game Gear / SG-1000**: [SMS Plus GX](https://github.com/libretro/smsplus-gx)
  (GPL-2.0-or-later; BSD-3-Clause Z80 and MAME SN76489 PSG), PAL/NTSC timing, battery SRAM.
- **Pokemon Mini**: [PokeMini](https://github.com/libretro/PokeMini) (GPL-3.0-or-later), FreeBIOS
  built in, generated PSG audio at 44.1 kHz, EEPROM saves.
- **Game Boy Advance (not on ESP32-S3)**: gpSP with the RV32 JIT for ESP32-P4 and ESP32-S31 from
  [ashkan89/retro-go](https://github.com/ashkan89/retro-go) (GPL-3.0 integration, GPL-2.0+
  core, open replacement BIOS built in), 240x160, 32,768 Hz stereo audio, battery SRAM, save
  states, 12-button input.
- **ZX Spectrum 48K**: the instruction-stepped JLS Z80 and Spectrum machine timing from
  [ESPectrum](https://github.com/EremusOne/ESPectrum) (GPL-3.0-or-later), with 48K `.z80` and
  `.sna` snapshots, `.tap` and standard-speed `.tzx` loading, keyboard matrix input, Kempston
  joystick and beeper audio. OpenSE BASIC 3.2.1 is the built-in replacement ROM; a user-provided
  `48.rom` takes precedence.

Retro Lab is not affiliated with or endorsed by Nintendo, Sega or any other trademark
owner. All trademarks belong to their respective owners. Proprietary ROMs, BIOS files and boot
ROM dumps are not bundled; OpenSE BASIC is a free replacement ROM. Put your own legally owned
files in the system folders below.

The package and its `common/` HAL sources are GPL-3.0-only (`LICENSE`). Vendored cores, upstream
commits, local edits and license notes are in `third_party/README.md`. The package ships the license texts and
notices from `assets/`. Update `assets/THIRD_PARTY_LICENSES.txt` when a vendored component changes.

## Status

| Target | Verified |
|---|---|
| **Tab5** (ESP32-P4 rev1, 720x1280 panel, 1280x720 landscape view) | Launcher, pause menu, touch/menu input and GB/GBC/NES/SMS/GG/SG-1000/Pokemon Mini/GBA sessions. Async PPA hardware-framebuffer presenter with 2x/3x/4x/5x integer scaling; GB/NES/SMS/GG/PM/GBA run at ~60 fps (PAL NES 50 Hz) with 0 dropped frames. GBA heavy scenes use automatic 30 fps frameskip to keep emulation/audio at full speed. |
| **T-Deck Plus** (ESP32-S3, 320x240) | Launcher, pause menu, keyboard/trackpad and GB/GBC/NES/SMS/GG/SG-1000/Pokemon Mini sessions. Direct SPI band presenter with worker-side 1.5x scaling for GB/GBC and 1:1 NES/Sega frames; GB/GBC/NES/Sega/PM at ~60 fps. ZX PSRAM timing is pending an owner device re-measurement. GBA is disabled on S3 (placeholder binary; GBA tab hidden). |
| **ESP32-S31** (1024x600 RGB panel, 8.6 MB of PSRAM free) | GBA games run at ~60 fps with audio, 3x scaling with the PPA and 0 dropped frames. Loading new areas can briefly trigger the automatic frameskip. The other cores start and run at 60 fps with minimal test ROMs. |
| **Linux aarch64** (uConsole with a Raspberry Pi CM5, 1280x720) | Launcher and all cores start. GB/GBC/NES draw 55-57 fps, Sega and Pokemon Mini 30 fps, GBA 28 fps with the smoothing software scaler. Audio works. |
| **Linux x86_64** | Builds and packages all apps. |

The shared pause/settings menu supports direct touch on row taps and D-pad/keyboard/gamepad
focus; see its sections below. Settings and all 12 button bindings live in the shared
`config.txt` under the package user directory (`tactility.retrolab`). The launcher's **INPUT**
button or `I` opens the global **CONTROLS** screen (gamepad always, keyboard when a keyboard
device is present).

## Build and install

```sh
py tt.py app build -p Apps/RetroLab -a esp32p4
py tt.py app build -p Apps/RetroLab -a esp32s31
py tt.py app build -p Apps/RetroLab -a esp32s3
py tt.py app install Apps/RetroLab/build/tactility.retrolab.app --host <device>
py tt.py app run -p Apps/RetroLab --host <device>
```

Linux simulator build (from WSL/Linux, SDK `platform-linux-x86_64`):

```sh
TACTILITY_SDK_PATH=/path/to/.tactility TACTILITY_SDK_VERSION=<version> \
  python3 /path/to/.tactility/sdk/<version>/tools/app.py build -p Apps/RetroLab -a linux-x86_64
```

The package is `Apps/RetroLab/build/tactility.retrolab.app`. Each core directory is an
independent CMake project; the shared HAL sources live in `common/` and upstream Gfx lives
unmodified in `Libraries/Gfx`.

## ROMs, saves and autostart

Put ROMs under the storage root:

```
/sdcard/retro-lab/roms/gb/        *.gb
/sdcard/retro-lab/roms/gbc/       *.gbc
/sdcard/retro-lab/roms/nes/       *.nes
/sdcard/retro-lab/roms/sms/       *.sms
/sdcard/retro-lab/roms/gg/        *.gg
/sdcard/retro-lab/roms/sg/        *.sg
/sdcard/retro-lab/roms/pokemini/  *.min
/sdcard/retro-lab/roms/gba/       *.gba   (not on ESP32-S3)
/sdcard/retro-lab/roms/zx/        *.z80, *.sna, *.tap, *.tzx, 48.rom (optional user Spectrum ROM override)
```

The launcher's **ROMS** button (or `R`) picks another root under the storage root; required
subfolders are created automatically (`gba` is only created/scanned where supported). The
launcher shows only system tabs that contain ROMs, plus `ALL`; the tab strip wraps when needed.

Battery saves live under each core app's user data directory as `saves/<system>/<stem>.srm`
(`gb`, `nes`, `sms`, `gg`, `sg`, `pokemini`, `gba`).
Writes go to a temporary file and are renamed atomically; dirty SRAM is flushed periodically,
when opening the pause menu, and on exit/quit.

Save states use four shared slots per ROM: `saves/<system>/<stem>.state` and
`.slot2.state`..`.slot4.state`. State files are tied to the same core build.

For automated testing, `/sdcard/retro-lab/autostart.txt` containing an absolute ROM path bypasses
the picker and launches the matching core directly. Quitting the game returns to the picker.

## Controls

Twelve actions are remappable globally from the launcher's **CONTROLS** screen:

| Action | Keyboard default | Gamepad default | Touch |
|---|---|---|---|
| D-pad | Arrow keys / WASD | D-pad / left stick | D-pad cross (left) |
| A / confirm | Z / Space / Enter on launcher | South | A circle (right) |
| B | X | East | B circle (right) |
| X | C | West | — (GBA has no X) |
| Y | V | North | — (GBA has no Y) |
| L | F | LB | L rectangle (GBA overlay) |
| R | G | RB | R rectangle (GBA overlay) |
| Start | Enter | Start | STA (top-center pair) |
| Select | Backspace | Back | SEL (top-center pair) |
| Menu | Esc / Q | Guide or Back+Start | M top-right; menu rows directly |

The launcher's own navigation uses fixed keys and gamepad positions; `I` opens CONTROLS, `R`
opens the ROM folder picker, and the Start+Back menu combo is latched until both buttons are
released so releasing one slightly early cannot leak a press into the open menu.

ZX supports 48K `.z80` and `.sna` snapshots, `.tap` tapes, and standard-speed TZX blocks. It boots
**ZX BASIC** with built-in OpenSE BASIC 3.2.1. An optional user ROM at `roms/zx/48.rom` overrides
OpenSE.

| Input | Spectrum action |
|---|---|
| Letters, digits, Space, Enter | Keyboard matrix |
| Shift | CAPS SHIFT |
| Alt | SYMBOL SHIFT |
| Sym-layer characters | Matching SYMBOL SHIFT chord |
| Backspace | CAPS SHIFT+0 (DELETE) |
| Shift+digit (T-Deck: Shift+Sym+digit key) | CAPS SHIFT+digit (EDIT, CAPS LOCK, GRAPHICS, ...) |
| Shift+Enter | CAPS SHIFT+SYMBOL SHIFT for two frames; enters E mode without Enter |
| Trackball movement | Cursor keys (CAPS SHIFT+5/6/7/8) |
| Trackball click | ENTER; hold 1 s for pause menu |
| Gamepad D-pad and A/B/Start | Kempston directions and fire |
| Touch D-pad and A/B | Kempston directions and fire |
| Alt+Enter, touch M | Pause menu |
| Ctrl+Alt+Q (USB keyboard) | Pause menu |

For example, type `BEEP` with Shift+Enter followed by Alt+Z, then enter `1,0` and Enter. Tapes
type `LOAD ""` automatically and load standard data blocks. ZX PSRAM timing on T-Deck Plus is
pending an owner device re-measurement. ESP32-P4, ESP32-S31 and Tab5 builds have not been
device-tested.

Touch controls use one consistent layout: `SEL`/`STA` centered along the top, D-pad left, A/B
right, `M` top-right. Wide side margins (Tab5) put the D-pad/A-B cluster in the margins outside
the game; compact panels anchor them over the frame corners. GBA adds L/R shoulder rectangles.
Multi-touch is supported; the overlay reveals on touch, hides after about 3 seconds without
touch, and hides immediately on keyboard/trackball/gamepad input. Distance touch polling is
slowed while the overlay is hidden.

## Pause / settings menu

Open with `Q`/Esc, gamepad Guide or Back+Start, or the touch `M` button. While open, game touch
injection is suppressed and menu touch taps edit rows directly; focus navigation works with
keyboard/trackpad/gamepad.

- **Resume**
- **Volume / Mute** (software output trim in 10% steps)
- **VIDEO**: global scale (`FIT`/`INTEGER`), smoothing (`AUTO`/`ON`/`OFF`), frame skip
  (`AUTO`/`OFF`/`HALF`), 8 DMG palettes and 6 NES palettes.
- **INPUT**: touch overlay (`AUTO`/`ALWAYS`/`OFF`) and left-handed layout.
- **SEGA**: FM sound and sprite-limit toggles (hidden for SG-1000).
- **STATE**: four save-state slot cards with save/load/back (LOAD only for existing slots).
- **QUIT**: flush SRAM and return to the Retro Lab launcher.

## Audio and presentation notes

- The HAL renders core frames into RGB565 and presents via one of three paths: async PPA
  hardware-framebuffer scaling/rotation (Tab5, ESP32-S31; in steps of 1/16 when no integer scale
  fills the display well), async direct SPI bands (T-Deck Plus), or a
  software fallback presenter. GBA and other cores whose adapter supports it render straight
  into HAL output slots; the launcher uses Gfx.
- Core audio is resampled to 44.1 kHz in the HAL using integer fixed-point linear
  interpolation and an 8192-frame ring (32 KiB). 22,050 Hz cores (GB/GBC/NES) use an exact
  2x path; GBA's 32,768 Hz uses a core-reported rate scale so full-speed play runs the nominal
  step, and sustained slowdowns stretch smoothly instead of underrunning. The half-duplex
  codec stream itself is provided by Tactility's `audio-stream` device.
- GBA on P4 and S31 uses the RV32 JIT with the base ISA + RVC (no Zba/Zbb/Zbs/Zcb selectors).
  ROM cache budget is 14 MiB (3 MiB reserve) on a clean Tab5 boot: 8 MiB cartridges fit fully,
  16 MiB cartridges keep 14/16 MiB resident, and 32 MiB cartridges page 32 KiB chunks from SD
  on demand (expect load/stutter, since the device has ~28 MB total PSRAM). Heavy scenes can
  trigger automatic 30 fps frameskip so CPU/audio stay at 60 fps; light scenes return to full
  rate. An ESP32-S31 with 8.6 MB of free PSRAM gets a 1 MiB ROM cache, so most of a cartridge is
  paged from SD. ESP32-S3 ships only a placeholder GBA binary and hides the GBA tab/folder.
- The Tab5 is ESP32-P4 rev1, which runs at 360 MHz (rev3 parts run at 400 MHz). Heavy GBA
  scenes are CPU-bound on rev1; this is why automatic frameskip exists.

## Layout

```
manifest.properties          package metadata: launcher + 5 hidden core binaries
README.md, LICENSE           documentation and GPL-3.0-only license
assets/                      license texts and notices that ship in the package
common/                      shared HAL, menu/settings and CMake helper
retro-launcher/              direct-rendered ROM picker + launcher UI
retro-gb/                    Walnut-CGB (GB/GBC)
retro-nes/                   nofrendo (NES)
retro-sega/                  SMS Plus GX (SMS/GG/SG-1000)
retro-pokemini/              PokeMini
retro-gba/                   gpSP (GBA, P4/S31 RV32 JIT; S3 placeholder)
retro-zx/                    ESPectrum/JLS instruction-stepped Z80 (48K)
third_party/                 vendored cores and licenses; see third_party/README.md
icon.svg, icon_mono.svg      package icons
```
