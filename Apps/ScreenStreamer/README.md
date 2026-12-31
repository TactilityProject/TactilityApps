# Screen Streamer

PC screen streaming and USB display receiver for the M5Stack Tab5, packaged as a Tactility
app + kernel module. The companion desktop app is [Tactility Screen Streamer](https://github.com/Shadowtrance/Tactility-Screen-Streamer).

## Status

- The kernel module includes the MIT-licensed `usb_device` high-speed DWC2 USB device stack from [esp-devkit](https://github.com/Hiroki-Kawakami/esp-devkit), the protocol and event queue from [Tab5-Screen-Streamer](https://github.com/Hiroki-Kawakami/Tab5-Screen-Streamer), and its `lz4_block` decompressor.

- Starting the app stops Tactility's `usbhost0` (the USB-A OTG host controller), stops LVGL, and runs a USB 2.0 high-speed composite device with three WinUSB vendor interfaces (control, video, audio), matching the upstream device identity.

- Drawing works: `CLEAR`, `FILL`, `DRAW_DIRECT` (JPEG/RAW/LZ4), `DRAW_BLIT` (JPEG/RAW/LZ4 with PPA rotation/scaling), `SWAP`, `DISPLAY_POWER`, and `SET_BRIGHTNESS`.
  JPEG goes through Tactility's `jpeg-module` hardware decoder; the panel is driven directly through the kernel display framebuffers. PC App streaming uses two framebuffers as the protocol expects; monitor modes rotate through all available framebuffers.  
  JPEG full-screen rows and JPEG `DRAW_BLIT` use the upstream `jpeg_decode_enhanced` strip pipeline (hardware JPEG into two DMA strip buffers, then PPA straight to the framebuffer) compiled into `jpeg-module` from `esp-devkit`.

- The device reports orientation 1 (landscape, matching LVGL rotation 90).

- Input has the three protocol modes for touch and keyboard:

  - **HID (default):** touch is a boot-mouse trackpad (one finger moves the pointer, a tap clicks, tap-and-hold right-clicks, a two-finger tap right-clicks, two fingers drag to scroll, and a tap followed by a drag drags).  
  A Tab5 Keyboard is exposed as a boot keyboard; attaching or detaching it while streaming restarts the USB device so the host re-enumerates with the keyboard interface added or removed.  
  Input modes return to HID when a session ends.

  - **Event:** the module sends `EV_TOUCH` / `EV_KEY` from the kernel touch device and the Tab5 Keyboard. The PC client switches touch to Event while touch injection is enabled.
    Windows touch then provides tap-and-hold right-click and one-finger drag scrolling natively; multi-finger touches are suppressed so they do not turn into two left clicks.
  - **None:** input is ignored.

- Audio works through a UAC 2.0 speaker ("Tab5 Speaker" on the PC) at 44.1 kHz stereo and through the bulk audio protocol (`AUDIO_FORMAT` / `AUDIO_DATA`). PCM goes through Tactility's audio stream device (ES8388 speaker output). The PC's volume slider and mute control the codec through UAC feature-unit requests; `SET_VOLUME` controls bulk audio volume.

- Sessions time out after 3 seconds without a vendor-endpoint message (`EV_CLOSED`). When no session is active, the panel shows a waiting/status screen drawn with the Gfx library (USB disconnected or waiting for the PC client to start streaming).

- **Menu and exiting:** swipe in from the bottom-right corner of the screen to open the full-screen menu overlay (Close / Exit, plus USB and streaming status). While the overlay is visible the stream is clipped away and the PC is told to redraw when it closes. A three-finger hold also exits directly. Two-finger touch is reserved for the trackpad (right-click and scroll), so it no longer closes the app.

- The module turns off Tab5's USB-A 5V boost while acting as a USB device, so the port does not back-feed 5V into the host and trip its overcurrent protection. On Tab5 the rail is a board power-supply control (exposed as "Power output" in the Power app); the module saves the current setting and restores it when it stops. Power app controls are persisted to `/sdcard/tactility/settings/power.properties` and restored at boot.

- **Main app:** a Tactility Material home screen with a hero PC App Streaming card and a USB Monitor card. Each opens a setup screen with numbered steps, a QR code link to the Tactility Screen Streamer setup guide, options and a Start button. PC App options are USB Audio, Touch Input and Keyboard Input; USB Monitor offers DisplayLink (Windows/Linux) or Generic USB Display (Linux). Options are saved in the app's `settings.properties`. The monitor modes show a waiting screen and use the same bottom-right-corner menu (Close / Exit) and three-finger hold exit.

- **USB Monitor:** DisplayLink (DL-1x5) and Generic USB Display adapters are implemented with the upstream vendor control protocols, 16-bit RGB565 output and the Gfx-drawn status screen.
  DisplayLink parses transfers on a worker task, renders into cached 256x32 tiles (preferring internal SRAM like the upstream renderer, with PSRAM fallback) with per-region dirty tracking, and blits tiles asynchronously through PPA into the back panel framebuffer with asynchronous write-back into the adapter's sparse graphics memory. Framebuffer flips redraw the dirty row span directly from the contiguous linked VRAM buffer through PPA. GUD bulk rectangles are drawn directly with PPA and coalesced before a flip. Both modes use 32x32 damage cells between framebuffers instead of presenting a full canvas on every update. DisplayLink was verified against the Windows DisplayLink driver; GUD's control requests and bulk RGB565 drawing were verified with a userspace GUD host on Windows (the Linux kernel `gud` driver binds the same vendor interface).

## Desktop companion app

The PC companion lives in its own repository:

[Tactility Screen Streamer](https://github.com/Shadowtrance/Tactility-Screen-Streamer)  
It is a single self-contained pure-Rust + egui executable with native USB (`nusb`),
Windows Graphics Capture / Linux `xcap` (with KDE Plasma 6 Wayland portal fallback), 4-band
JPEG streaming, tray/close-to-tray, and Windows Event-mode input injection.  
The setup QR codes in this app link to
[docs/pc-app.md](https://github.com/Shadowtrance/Tactility-Screen-Streamer/blob/main/docs/pc-app.md)
and
[docs/usb-monitor.md](https://github.com/Shadowtrance/Tactility-Screen-Streamer/blob/main/docs/usb-monitor.md).

## Third-party code

- `third_party/usb_device` - MIT, Copyright (c) 2026 Hiroki Kawakami (esp-devkit)
- `jpeg_decode_enhanced` sources in `TactilityWork/Modules/jpeg-module` - MIT, Copyright
  (c) 2026 Hiroki Kawakami (esp-devkit); license text is in
  `TactilityWork/Modules/jpeg-module/LICENSE-esp-devkit.txt`
- `common/screenstreamer_protocol.hpp`, the event queue, `third_party/lz4_block`, and the DisplayLink
  tile/damage rendering design adapted in `monitor.cpp` - MIT, Copyright (c) 2026 Hiroki
  Kawakami (Tab5-Screen-Streamer)
- `Libraries/Gfx` (Apache-2.0) is compiled into the module for the waiting and menu screens.

The license texts are in `third_party/LICENSE-esp-devkit.txt` and `third_party/LICENSE-Tab5-Screen-Streamer.txt`.
