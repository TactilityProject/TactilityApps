// SPDX-License-Identifier: GPL-3.0-only
/* Adapter between the Tactility HAL and SMS Plus GX (GPL-2.0-or-later, BSD-3-Clause parts). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool sega_core_init(const char* romPath, const char* savePath, int* errorOut);
bool sega_core_is_gg(void);
bool sega_core_is_sg(void);
bool sega_core_is_pal(void);
int sega_core_frame_width(void);
int sega_core_frame_height(void);
uint32_t sega_core_frame_rate(void);

/** Maps canonical RG_KEY_* bits to the core's pad/system inputs. */
void sega_core_set_pad(uint32_t keys);

/** Applies user-facing Sega options (FM, sprite limit, GG 4:3 stretch vs square pixels). */
void sega_core_set_options(bool fm_enabled, bool sprite_limit, bool gg_aspect_43);

/** Flushes battery SRAM if it changed since the last save. */
bool sega_core_flush_save(void);

/** Saves/loads a quick save state file. */
bool sega_core_save_state(const char* path);
bool sega_core_load_state(const char* path);

/** Runs one emulated frame and copies the visible viewport into framebuffer when draw is true. */
void sega_core_run_frame(bool draw, uint16_t* framebuffer);

/** Returns the stereo s16 output produced by the last frame. */
size_t sega_core_render_audio(const int16_t** samples);

void sega_core_shutdown(void);

#ifdef __cplusplus
}
#endif
