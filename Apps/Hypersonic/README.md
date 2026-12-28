# Hypersonic

A standalone horizontal neon shoot-'em-up for Tactility, built on `Libraries/Gfx` rather than LVGL
or a general game engine.

## Highlights

- Five authored stages — **Orbitfall**, **Shard Reach**, **Cinder Expanse**, **Static Front** and
  **Null Citadel** — each with a GET READY intro, scripted waves, a stage hazard, a unique
  three-phase boss and a bonus tunnel. Campaign ends at **CITADEL CLEARED**; optional **Endless**
  mode loops the campaign with rising pressure.
- Five boss patterns and hulls: **Sable Warden** (aimed/ring fire, `CORE RUPTURE`), **Prism Lattice**
  (sweeping gate beams, `LATTICE COLLAPSE`), **Brood Carrier** (missiles/Darter launches,
  `BROOD RELEASE`), **Tempest Node** (electric rings, aimed fans, charged beam, `ARC SURGE`) and
  **Null Sovereign** (the final mixed pattern, `NULL COLLAPSE`).
- Five enemy types, Amiga-style group choreography (spirals, orbit rings, snake chains, dive wings,
  figure-eights) and stage-specific hazards: asteroid storms, meteor gates, lava plumes, lightning
  plus wind, and the moving trench.
- Three ships with distinct silhouettes and stats: **Kite** (fast, small, light guns), **Lumen**
  (balanced) and **Bulwark** (slow, large, heavy guns and an extra life).
- Seven-slot loadout bar — speed, guns, side, homing, plasma, laser and stealth — fed by all-clear
  wave tokens. Guns, Plasma and Laser are mutually exclusive primaries; Side is a support slot,
  disabled while Laser is active.
- Power-ups, weapon-power capsules and smart bombs. Pickups are tagged `PWR`, `SHD`, `BOMB`, `1UP`
  and `TKN` with type-coloured rings.
- Enemies are damage-immune until they visibly enter the playfield; shots pass through them so
  auto-fire cannot delete a ship at the edge.
- Neon shell: glass panels, display-face wordmark and headers, full-label HUD, segmented boss bar,
  seven-slot loadout bar, touch bomb key, optional scanlines, FPS counter and run summaries.
- Nine Bleep tracks: *Ignition* (title), *Iron March*, *Overdrive*, *F# Assault*, *Static Front*,
  *Null Citadel*, *Slipstream* (tunnel), *Clear Vector* (stage clear) and the boss theme.
- Easy / Normal / Hard difficulty, persistent audio/difficulty/mode/video settings, stage select,
  last-ship memory and the best score on title, game-over and victory screens.

## Controls

| Input | Action |
|---|---|
| Arrows / WASD | Move |
| Enter / Space | Confirm menus; in play, spend a token on the highlighted slot |
| Ship select | Left/Right choose a hull; Up/Down move to Launch/Back; Enter launches |
| Stage select | Up/Down walk the stages then Launch/Back; Left/Right change ship or button; Enter activates |
| Loadout bar | Tap a slot to spend a token there |
| B | Smart bomb (keyboard) |
| P | Pause / resume |
| Escape | Exit |
| Trackball | Roll to move/navigate, click to confirm |
| Touch | Drag to steer with the ship offset right of the finger |
| Touch tap | Activate menu rows; tap the pause icon, loadout slot or bomb key in-game |
| Two-finger tap | Smart bomb |
| Two fingers held 1.5 s | Exit (touch-only devices) |
| Trackball click held 1.5 s | Exit |
| Unit-Joystick2 | Move; press for smart bomb / confirm / spend token |
| Gamepad | Left stick or D-pad to move/navigate, A to confirm, B or X for smart bomb, Start to pause, Back to exit |

The ship auto-fires. An M5Stack Unit-Joystick2 on a Grove I2C port (or another I2C bus) is detected
at startup; the Controls screen shows DETECTED or NOT FOUND.

## Menus and modes

- Title: **START / STAGE SELECT / SETTINGS / QUIT**. START opens ship select, then starts at Stage 1.
- **STAGE SELECT** is always available for practice. Up/Down walks the five stages and then the
  Launch/Back row; Left/Right changes the ship or the highlighted button; Enter launches or activates
  Back. On touch, tap a stage row then Launch.
- Settings: Audio (Music+SFX / SFX only / Off), Difficulty, Mode, Show FPS, Scanlines, Flash FX,
  Controls and Back.
- Pause: **Resume / Restart Stage / Settings / Title**. Game over: **Retry Stage / Title**, plus
  stages cleared, kills, time and bombs used.
- **Campaign** ends at the Stage 5 victory screen. **Endless** repeats the five stages after Stage 5;
  enemy and boss health, fire rate and spawn pressure rise each loop until the run ends.
- Difficulty changes starting lives, wave counts, enemy health/fire rate and boss HP/attack rate.
  Base lives are 5 / 4 / 3; Bulwark adds one. Boss HP also scales with the best primary tier
  (+2% / +5% / +8% per tier by difficulty).
- Audio mode, difficulty, game mode, FPS, scanlines, flash preference and the last chosen ship
  persist between sessions.

## Stages

| Stage | Hazard | Boss |
|---|---|---|
| 1. Orbitfall | Asteroid storm | Sable Warden |
| 2. Shard Reach | Meteor shower + full-width gate beams | Prism Lattice |
| 3. Cinder Expanse | Falling meteors + vertical lava plumes | Brood Carrier |
| 4. Static Front | Telegraphed lightning + wind push | Tempest Node |
| 5. Null Citadel | Moving trench + meteors + lightning | Null Sovereign |

After each boss, a short bonus tunnel runs through a moving corridor with six collectibles and a
forgiving scrape (spark and brief slowdown, no life loss). A perfect 6/6 run ends the tunnel early
and adds a bonus. The tunnel hands off to the next stage; after Stage 5 it leads to the campaign
victory or the next Endless loop.

## Progression and combat

- Destroying an entire wave drops a token; a missed straggler means no token. Dying costs a life,
  one Speed tier and one tier of the active primary (a heavy primary falls back to Guns when
  emptied), then replays the current wave after a short GET READY.
- Very low loadouts receive a supply token before a boss. Reaching Stage 3 grants an extra life.
- Guns keeps the forward-spread tiers; Plasma fires heavy orbs (1/2/3 across tiers); Laser is a
  continuous beam that gets stronger and wider; Side fires normal bullets above and below; Homing
  missiles steer toward targets; Speed raises handling and tightens touch follow; Stealth grants a
  short invulnerable burst.
- Smart bombs clear enemy fire and damage every enemy/boss on screen.

| Enemy | Behaviour |
|---|---|
| Drone | Weak, flies straight with a sine wobble |
| Darter | Fast diamond fighter, wide zig-zag |
| Fighter | Aims single shots at the ship |
| Gunner | Settles on the right and fires three-way aimed spreads |
| Asteroid | Slow, tough, guaranteed power-up drop |

Stage escorts and hazards add spiral/orbit/snake/dive/figure-eight groups. Bosses use three HP
phases; their final phases add the named rupture/collapse/release/surge behaviours above.

## Assets and tools

The app loads art and music at runtime from its packaged `assets/` folder:

- `assets/art/hypersonic-atlas.tga` — 256×309 32-bit sprite atlas, editable in any image editor.
- `assets/art/hypersonic-atlas.txt` — frame name to rectangle map.
- `assets/art/background.tga` — 512×180 seamless parallax backdrop.
- `assets/music/*.bleep` — title, five stage themes, tunnel, stage clear and boss themes, editable
  in BleepMixer.

Regenerate art with `py tools/make_atlas.py` (needs Pillow) and music with
`py tools/make_music.py`; the art tool also writes preview PNGs next to the TGAs.
`tools/bleep_render.cpp` renders a `.bleep` to a 22050 Hz mono WAV on the host using the game's
synth and gain. `tools/music_dsl.py` holds the shared pattern DSL and `tools/music_lab.py` the theme
candidates. `Libraries/Gfx` provides the TGA loader and optional software scaler.

## Where to change things

- `main/Source/Game.cpp` — screen flow, run setup and music selection.
- `main/Source/GamePlay.cpp` — waves, enemies, bullets, player, power-ups, hazards and tunnel.
- `main/Source/GameBoss.cpp` — boss patterns, phases and death sequence.
- `main/Source/GameDraw.cpp` — world, stage props, HUD, effects and fades.
- `main/Source/GameUi.cpp` — title, ship/stage select, settings, controls and summary panels.
- `main/Source/GameMenu.cpp` / `GameSettings.cpp` — menu actions, preferences and difficulty scaling.
- `main/Source/Sprites.cpp` — atlas loading and frame map.
- `main/Source/Audio.cpp` — `.bleep` assets, music voices 0-3 and the separate SFX synth (voices 0-2
  plus the boss siren voice).
- `main/Source/Input.cpp` — keyboard/trackball/touch/Unit-Joystick2 mapping and menu edges.
- `main/Source/main.cpp` — display transform, lifecycle and the fixed 60 Hz logic loop.

Settings and the high score live at the app's user-data path
(`.../tactility.hypersonic/settings.properties`).
