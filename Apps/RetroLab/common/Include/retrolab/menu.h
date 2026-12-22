// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RG_MENU_GB_PALETTE_COUNT 8
#define RG_MENU_NES_PALETTE_COUNT 6
#define RG_MENU_STATE_SLOTS 4

#define RG_MENU_FLAG_GB_PALETTE  (1u << 0)
#define RG_MENU_FLAG_SEGA        (1u << 1)
#define RG_MENU_FLAG_NES_PALETTE (1u << 3)
#define RG_MENU_FLAG_STATES      (1u << 4)

#define RG_SCALE_FIT     0
#define RG_SCALE_INTEGER 1

typedef enum {
    RG_MENU_RESUME = 0,
    RG_MENU_QUIT = 1,
    RG_MENU_SAVE_STATE = 2,
    RG_MENU_LOAD_STATE = 3,
} rg_menu_result_t;

/** Loads persisted package settings and applies app audio volume/mute. */
void rg_menu_load_settings(void);

uint8_t rg_menu_get_volume(void);
uint8_t rg_menu_get_gb_palette(void);
uint8_t rg_menu_get_nes_palette(void);
bool rg_menu_get_sega_fm(void);
bool rg_menu_get_sega_sprite_limit(void);
uint8_t rg_menu_get_scale_mode(void);

/**
 * Sets which save-state slots currently have a file. Bit n (0..RG_MENU_STATE_SLOTS-1)
 * corresponds to slot n+1 in the STATE menu. Call before rg_menu_run().
 */
void rg_menu_set_state_slots(uint32_t slot_mask);

/**
 * Slot selected when rg_menu_run() returned RG_MENU_SAVE_STATE or RG_MENU_LOAD_STATE
 * (0..RG_MENU_STATE_SLOTS-1). Slot 0 keeps the legacy .state path; slots 1..3 are .slot2.state
 * .. .slot4.state.
 */
int rg_menu_get_state_slot(void);

/** Runs the pause/settings menu until resume/quit. Draws in core-frame coordinates. */
rg_menu_result_t rg_menu_run(int frame_width, int frame_height, const char* title, uint32_t flags);

#ifdef __cplusplus
}
#endif
