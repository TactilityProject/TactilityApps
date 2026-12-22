// SPDX-License-Identifier: GPL-3.0-only
/* Adapter between the RetroLab HAL and the vendored nofrendo core. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NOFRENDO_PAD_A 0x01
#define NOFRENDO_PAD_B 0x02
#define NOFRENDO_PAD_SELECT 0x04
#define NOFRENDO_PAD_START 0x08
#define NOFRENDO_PAD_UP 0x10
#define NOFRENDO_PAD_DOWN 0x20
#define NOFRENDO_PAD_LEFT 0x40
#define NOFRENDO_PAD_RIGHT 0x80

bool nofrendo_core_init(const char* romPath, const char* savePath, int* errorOut);
void nofrendo_core_set_pad(uint8_t buttons);
void nofrendo_core_run_frame(bool draw, uint16_t* framebuffer);
const int16_t* nofrendo_core_audio(size_t* frames);
int nofrendo_core_refresh_rate(void);
bool nofrendo_core_is_pal(void);
void nofrendo_core_set_palette(uint8_t palette_index);
bool nofrendo_core_flush_save(void);
bool nofrendo_core_save_state(const char* path);
bool nofrendo_core_load_state(const char* path);
void nofrendo_core_shutdown(void);

#ifdef __cplusplus
}
#endif
