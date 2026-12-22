// SPDX-License-Identifier: GPL-3.0-only
/* Adapter between the RetroLab HAL and pce-go (PC Engine / TurboGrafx-16). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PCE_FRAME_WIDTH 256
#define PCE_FRAME_HEIGHT 192
#define PCE_SAMPLE_RATE 22050

bool pce_core_init(const char* romPath, int* errorOut);
void pce_core_set_keys(uint32_t keys);
void pce_core_run_frame(bool draw, uint16_t* framebuffer);
/* Returns stereo interleaved s16 samples for the last output frame. */
const int16_t* pce_core_audio(size_t* frames);
bool pce_core_save_state(const char* path);
bool pce_core_load_state(const char* path);
void pce_core_shutdown(void);

#ifdef __cplusplus
}
#endif
