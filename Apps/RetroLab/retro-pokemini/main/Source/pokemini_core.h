// SPDX-License-Identifier: GPL-3.0-only
/* Adapter between the RetroLab HAL and the vendored PokeMini core (GPL-3.0-or-later). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define POKEMINI_FRAME_WIDTH 256
#define POKEMINI_FRAME_HEIGHT 192
#define POKEMINI_SAMPLE_RATE 44100

bool pokemini_core_init(const char* romPath, const char* savePath, int* errorOut);
void pokemini_core_set_keys(uint32_t keys);
void pokemini_core_run_frame(bool draw, uint16_t* framebuffer);
/* Returns stereo interleaved s16 samples for the last output frame (consumed next call). */
const int16_t* pokemini_core_audio(size_t* frames);
bool pokemini_core_flush_save(void);
bool pokemini_core_save_state(const char* path);
bool pokemini_core_load_state(const char* path);
void pokemini_core_shutdown(void);

#ifdef __cplusplus
}
#endif
