// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RG_SETTINGS_KEYMAP_COUNT 12

/* Keymap indices: UP, DOWN, LEFT, RIGHT, A, B, X, Y, L, R, START, SELECT. */
typedef enum {
    RG_KEYMAP_UP = 0,
    RG_KEYMAP_DOWN,
    RG_KEYMAP_LEFT,
    RG_KEYMAP_RIGHT,
    RG_KEYMAP_A,
    RG_KEYMAP_B,
    RG_KEYMAP_X,
    RG_KEYMAP_Y,
    RG_KEYMAP_L,
    RG_KEYMAP_R,
    RG_KEYMAP_START,
    RG_KEYMAP_SELECT,
} rg_keymap_action_t;

/** Shared package-wide settings stored in config.txt. */
typedef struct rg_settings {
    uint8_t volume;
    uint8_t gb_palette;
    uint8_t nes_palette;
    uint8_t audio_muted;
    uint8_t sega_fm;
    uint8_t sega_sprite_limit;
    uint8_t touch_overlay;
    uint8_t touch_left_handed;
    uint8_t video_scale_mode; /* 0 FIT, 1 INTEGER */
    uint8_t video_smooth;
    uint8_t video_frame_skip;
    int32_t launcher_tab;
    uint32_t key_bindings[RG_SETTINGS_KEYMAP_COUNT];
    uint8_t gamepad_bindings[RG_SETTINGS_KEYMAP_COUNT]; /* GAMEPAD_BUTTON_* values */
    char rom_root[256];
    char launcher_rom[256];
} rg_settings_t;

/** Fills settings with defaults. */
void rg_settings_defaults(rg_settings_t* settings);

/** Default keyboard/gamepad binding for a keymap action. */
uint32_t rg_settings_default_key_binding(rg_keymap_action_t action);
uint8_t rg_settings_default_gamepad_binding(rg_keymap_action_t action);

/** Loads config.txt, clamping values and keeping defaults for missing keys. */
bool rg_settings_load(rg_settings_t* settings);

/** Writes config.txt. Returns false if the package directory/file cannot be written. */
bool rg_settings_save(const rg_settings_t* settings);

#ifdef __cplusplus
}
#endif
