// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <retrolab/hal.h>

#ifdef __cplusplus
extern "C" {
#endif

bool zx_core_init(const char* session_path);
void zx_core_shutdown(void);
const char* zx_core_rom_source(void);
void zx_core_set_input(uint32_t controller_buttons, const rg_hal_keyboard_key_t* keys, size_t key_count);
void zx_core_set_trackball_input(uint32_t directions, bool enter);
void zx_core_run_frame(uint16_t* framebuffer);
const int16_t* zx_core_audio(size_t* frames);

#ifdef __cplusplus
}
#endif
