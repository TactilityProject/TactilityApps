// SPDX-License-Identifier: GPL-3.0-only
/* Adapter between the Tactility HAL and the Walnut-CGB core (MIT). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Active-high joypad bits, matching Walnut-CGB's JOYPAD_* values. */
#define WALNUT_PAD_A 0x01
#define WALNUT_PAD_B 0x02
#define WALNUT_PAD_SELECT 0x04
#define WALNUT_PAD_START 0x08
#define WALNUT_PAD_RIGHT 0x10
#define WALNUT_PAD_LEFT 0x20
#define WALNUT_PAD_UP 0x40
#define WALNUT_PAD_DOWN 0x80

bool walnut_core_init(const char* romPath, const char* savePath, uint16_t* framebuffer, int* errorOut);
void walnut_core_set_framebuffer(uint16_t* framebuffer);
/** Selects one of the eight DMG palettes (0 green, 1 gray, 2 pocket, 3 contrast, 4 lime, 5 blue, 6 amber, 7 mint). */
void walnut_core_set_dmg_palette(uint8_t paletteIndex);
void walnut_core_set_pad(uint8_t buttons);
void walnut_core_set_rtc(int yday, int hour, int minute, int second);
void walnut_core_run_frame(void);
/** Renders the frame's stereo s16 audio; returns frame count (not sample count). */
size_t walnut_core_render_audio(const int16_t** samples);
bool walnut_core_save(void);
bool walnut_core_save_state(const char* path);
bool walnut_core_load_state(const char* path);
bool walnut_core_is_cgb(void);
void walnut_core_shutdown(void);

#ifdef __cplusplus
}
#endif
