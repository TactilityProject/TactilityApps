// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <retrolab/settings.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Emulator-facing HAL for the Tactility Retro Lab package.
 *
 * Cores talk to this API only: no LVGL, no Retro-Go rg_* framework and no board pins. The
 * Tactility backend presents through the async hardware-framebuffer/direct paths on devices
 * that support them and falls back to RetroLab's own software presenter (no gfx::Target); it
 * reads input/audio through the TactilityKernel device APIs. The host backend is a headless
 * implementation used by the benchmark harness.
 */

/** Button bits. The values match Retro-Go's rg_key_t so upstream documentation stays valid. */
typedef enum {
    RG_KEY_UP     = (1 << 0),
    RG_KEY_RIGHT  = (1 << 1),
    RG_KEY_DOWN   = (1 << 2),
    RG_KEY_LEFT   = (1 << 3),
    RG_KEY_SELECT = (1 << 4),
    RG_KEY_START  = (1 << 5),
    RG_KEY_MENU   = (1 << 6),
    RG_KEY_OPTION = (1 << 7),
    RG_KEY_A      = (1 << 8),
    RG_KEY_B      = (1 << 9),
    RG_KEY_X      = (1 << 10),
    RG_KEY_Y      = (1 << 11),
    RG_KEY_L      = (1 << 12),
    RG_KEY_R      = (1 << 13),
    RG_KEY_COUNT  = 14,
    RG_KEY_ANY    = 0xFFFF,
    RG_KEY_NONE   = 0,
} rg_key_t;

/** Keyboard modifier bits returned with currently held or recently released keys. */
#define RG_HAL_KEYBOARD_MOD_CTRL  (1u << 0)
#define RG_HAL_KEYBOARD_MOD_ALT   (1u << 1)
#define RG_HAL_KEYBOARD_MOD_SHIFT (1u << 2)

typedef struct rg_hal_keyboard_key {
    uint32_t code;
    uint8_t modifiers;
    uint8_t hid_keycode;
} rg_hal_keyboard_key_t;

typedef enum {
    RG_LOG_ERROR = 0,
    RG_LOG_WARN,
    RG_LOG_INFO,
    RG_LOG_DEBUG,
} rg_log_level_t;

typedef struct rg_hal_config {
    /** Logical emulator frame. The caller writes RGB565 pixels (native little-endian) here. */
    uint16_t width;
    uint16_t height;
    /** Audio output format (current cores emit 22,050 Hz stereo s16). */
    uint32_t audio_sample_rate;
    uint8_t audio_channels;
    /** Host/simulator only: bilinear scaling. Ignored by hardware scalers such as the PPA. */
    bool smooth;
    /** Show L/R shoulder buttons in the on-screen touch overlay (GBA). */
    bool shoulder_buttons;
} rg_hal_config_t;

/**
 * Takes over display/input/audio. The caller must have stopped the LVGL module first (the
 * Tactility backend does not stop it itself). On failure nothing stays acquired.
 *
 * On success the caller owns the framebuffer returned by rg_hal_framebuffer() until
 * rg_hal_shutdown().
 */
bool rg_hal_init(const rg_hal_config_t* config);

/** Releases all resources. Safe to call after a failed init; does not restart LVGL. */
void rg_hal_shutdown(void);

/**
 * Runs an emulator session entry point on a dedicated task pinned to core 1 (ESP32) so the
 * display/audio worker on core 0 runs in parallel with emulation. On single-core/host builds
 * this just calls entry(argc, argv).
 */
int rg_hal_run_session(int (*entry)(int, char**), int argc, char** argv);

/**
 * Determines how the user holds the display: from a "--rotation=N" argument, else from LVGL.
 * Call it before LVGL is stopped. rg_hal_run_session() does it for the emulators.
 */
void rg_hal_detect_rotation(int argc, char** argv);

/** Clockwise quarter turns that give a landscape view on a panel of the given native size. */
int rg_hal_get_view_rotation(int panel_width, int panel_height);

/** Argument that passes the rotation on to another Retro Lab app, which starts without LVGL. */
const char* rg_hal_get_rotation_argument(void);

/** RGB565 framebuffer, config->width * config->height pixels. */
uint16_t* rg_hal_framebuffer(void);

/**
 * Call once per frame before rendering, when the core can render into any caller-provided RGB565
 * buffer (NES). Returns the buffer to render this frame into; the following rg_hal_present()
 * queues that same buffer. On the direct 1:1 SPI path this lets the core render straight into
 * the output slot (no copy). Backends without that path return rg_hal_framebuffer().
 */
uint16_t* rg_hal_acquire_frame(void);

/** Presents the current framebuffer (plus touch-control hints when a touch screen is present). */
void rg_hal_present(void);

/** Releases a frame acquired with rg_hal_acquire_frame() without presenting it (e.g. when the
 * core skipped rendering that frame). No-op for the shared fallback framebuffer. */
void rg_hal_discard_frame(void);

/**
 * True when rg_hal_present() only composes and queues the frame for a display worker (the
 * direct SPI-panel path). Adapters should then present every emulated frame and let the HAL
 * drop frames only when both output buffers are busy, instead of skipping on compose cost.
 */
bool rg_hal_present_is_async(void);

/** Current button state as a bitmask of rg_key_t values. Also drains close events and input. */
uint32_t rg_hal_input(void);
/** Gamepad and touch controls only, excluding physical keyboard and trackball input. */
uint32_t rg_hal_controller_input(void);
/** Current physical trackball button state, for gestures that distinguish taps from holds. */
bool rg_hal_trackball_button_pressed(void);
/** Trackball movement held directions, without keyboard, gamepad or touch bits. */
uint32_t rg_hal_trackball_directions(void);

/** Asks the emulator loop to stop (window close event, app manager request, etc). */
void rg_hal_request_exit(void);
bool rg_hal_exit_requested(void);

/** Monotonic microseconds. */
uint64_t rg_hal_micros(void);

/** Sleeps (task-yielding) for approximately the given duration. */
void rg_hal_delay_us(uint32_t microseconds);

/** Queues interleaved s16 audio frames. Never blocks; drops audio when the queue is full. */
void rg_hal_audio_submit(const int16_t* interleaved_samples, size_t frames);

/** Sets software output volume as a percentage (0..100). Takes effect for subsequent audio. */
void rg_hal_set_audio_volume(uint8_t percent);

/** Sets app-level mute (independent of the host/Tactility system volume and mute). */
void rg_hal_set_audio_muted(bool muted);

/**
 * Sets how fast the core is actually producing audio relative to its nominal sample rate
 * (1.0 = full speed). Only affects cores whose rate is resampled by the HAL (not native
 * 44.1 kHz or exact 2x/22.05 kHz cores). Cores that can run below real time should update
 * this from their measured frame rate so the resampler keeps output continuous.
 */
void rg_hal_audio_set_rate_scale(float scale);

/** Configurable keyboard bindings for game buttons. */
void rg_hal_set_key_binding(rg_keymap_action_t action, uint32_t key_code);
uint32_t rg_hal_get_key_binding(rg_keymap_action_t action);
/** Pops the oldest raw keyboard press code (used by the remap capture UI). */
bool rg_hal_pop_key_press(uint32_t* out_key_code);
/** Returns held and two-frame release-latched physical key presses with modifier information. */
size_t rg_hal_keyboard_keys(rg_hal_keyboard_key_t* out_keys, size_t capacity);

/**
 * Suppresses the game touch overlay and game touch-button injection while the pause menu owns
 * the display. Keyboard/trackball input remains available; menu touch is read via
 * rg_hal_menu_touch(). Call with false before returning to the game.
 */
void rg_hal_set_menu_mode(bool enabled);

/**
 * Reads a direct menu touch tap in core-frame coordinates, independent of the game touch
 * overlay. Returns false when no touch device is available. *tapped is true on a short tap
 * release and the x/y outputs hold the tapped core-frame pixel.
 */
bool rg_hal_menu_touch(bool* down, int* x, int* y, bool* tapped);

/** On-screen touch controls: 0=auto (show on touch), 1=always, 2=off. */
void rg_hal_set_touch_overlay_mode(uint8_t mode);
uint8_t rg_hal_get_touch_overlay_mode(void);
/** Mirrors touch controls horizontally for left-handed play. */
void rg_hal_set_touch_left_handed(bool enabled);
bool rg_hal_get_touch_left_handed(void);

/** Frame skip: 0=auto, 1=off (present every frame), 2=half (render/present alternate frames). */
void rg_hal_set_frame_skip_mode(uint8_t mode);
uint8_t rg_hal_get_frame_skip_mode(void);

/** Scale mode: 0=fit, 1=integer (applies when the next session initializes HAL). */
uint8_t rg_hal_get_scale_mode(void);

/** False when no audio output exists or the backend has no audio support. */
bool rg_hal_audio_active(void);

/**
 * Resolves a path under the package user data directory (e.g. "saves" or "saves/gb/game.srm").
 * Does not create directories. Returns false when the path does not fit.
 */
bool rg_hal_user_path(const char* child, char* out_path, size_t out_path_size);

/** Resolves a path under the package assets directory. */
bool rg_hal_asset_path(const char* child, char* out_path, size_t out_path_size);

/** Creates a directory (and parents) in the user data directory. */
bool rg_hal_make_user_dir(const char* child);

/**
 * Resolves a path in the package-wide user data directory, which is shared by the launcher and
 * all core binaries (used for shared settings such as config.txt). Does not create directories.
 */
bool rg_hal_package_user_path(const char* child, char* out_path, size_t out_path_size);

/** Creates the package-wide user data directory and an optional child subdirectory (may be null). */
bool rg_hal_make_package_user_dir(const char* child);

/** Platform log hook. The Tactility backend forwards to LOG_*; host prints to stderr. */
void rg_hal_log(int level, const char* format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

#ifdef __cplusplus
}
#endif
