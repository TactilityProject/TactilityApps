// SPDX-License-Identifier: GPL-3.0-only
/* Nofrendo NES core integration for RetroLab.
 * Nofrendo is LGPL-2.0-only; section 3 of the GNU Library General Public License
 * permits converting it to a later GNU GPL version, and this package distributes
 * it under GPL-3.0-only. See third_party/README.md. */
#include "nofrendo_core.h"

#include <tactility/memory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nofrendo.h"
#include "nes/input.h"
#include "nes/rom.h"
#include "nes/state.h"

enum {
    SAMPLE_RATE = 22050,
    FRAME_WIDTH = 256,
    FRAME_HEIGHT = 224,
    CROP_TOP = 8,
    CROP_LEFT = 8,
};

static uint8_t vidbuf[NES_SCREEN_PITCH * NES_SCREEN_HEIGHT];
static uint16_t paletteStatic[256];
static uint16_t* palette = paletteStatic;
static uint16_t* blitTarget = NULL;
static char savePathCopy[256] = {};
static bool savePathAvailable = false;
static uint32_t saveHash = 0;
static bool saveHashValid = false;

static uint32_t hashSaveRam(const uint8_t* data, size_t size) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < size; i++) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

bool nofrendo_core_flush_save(void) {
    if (!savePathAvailable) {
        return false;
    }
    nes_t* nes = nes_getptr();
    rom_t* cart = nes != NULL ? nes->cart : NULL;
    if (cart == NULL || !cart->battery || cart->prg_ram_banks <= 0 || cart->prg_ram == NULL) {
        return false;
    }
    const size_t size = (size_t)cart->prg_ram_banks * ROM_PRG_BANK_SIZE;
    const uint32_t hash = hashSaveRam(cart->prg_ram, size);
    if (saveHashValid && hash == saveHash) {
        return true;
    }
    char tmpPath[260] = {};
    const int writtenPath = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", savePathCopy);
    if (writtenPath <= 0 || (size_t)writtenPath >= sizeof(tmpPath)) {
        return false;
    }
    FILE* file = fopen(tmpPath, "wb");
    if (file == NULL) {
        return false;
    }
    bool ok = fwrite(cart->prg_ram, 1, size, file) == size;
    if (fflush(file) != 0) {
        ok = false;
    }
    if (fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        remove(tmpPath);
        return false;
    }
    if (rename(tmpPath, savePathCopy) != 0) {
        remove(savePathCopy);
        if (rename(tmpPath, savePathCopy) != 0) {
            remove(tmpPath);
            return false;
        }
    }
    saveHash = hash;
    saveHashValid = true;
    return true;
}

/* Nofrendo renders 8-bit palette indexes; convert the visible 256x224 area into
 * the RGB565 target the HAL handed us. */
static void blitFrame(uint8* bmp) {
    if (bmp == NULL || blitTarget == NULL) {
        return;
    }
    const uint8_t* src = bmp + CROP_TOP * NES_SCREEN_PITCH + CROP_LEFT;
    uint16_t* dst = blitTarget;
    for (int y = 0; y < FRAME_HEIGHT; y++) {
        for (int x = 0; x < FRAME_WIDTH; x++) {
            dst[x] = palette[src[x]];
        }
        src += NES_SCREEN_PITCH;
        dst += FRAME_WIDTH;
    }
}

bool nofrendo_core_init(const char* romPath, const char* savePath, int* errorOut) {
    if (errorOut != NULL) {
        *errorOut = 0;
    }
    if (romPath == NULL) {
        if (errorOut != NULL) {
            *errorOut = 1;
        }
        return false;
    }

    nes_t* nes = nes_init(SYS_DETECT, SAMPLE_RATE, true, NULL);
    if (nes == NULL) {
        if (errorOut != NULL) {
            *errorOut = 1;
        }
        return false;
    }
    nes->blit_func = blitFrame;
    nes_setvidbuf(vidbuf);

    if (nes_loadfile(romPath) < 0) {
        nes_shutdown();
        if (errorOut != NULL) {
            *errorOut = 2;
        }
        return false;
    }

    uint16_t* builtPalette = (uint16_t*)nofrendo_buildpalette(NES_PALETTE_PVM, 16);
    if (builtPalette != NULL) {
        const struct MemoryPolicy policy = { .required = MEMORY_CAPABILITY_INTERNAL, .desired = 0, .alignment = 4 };
        uint16_t* internal = (uint16_t*)memory_alloc_with_policy(sizeof(paletteStatic), &policy);
        if (internal != NULL) {
            if (palette != paletteStatic) {
                memory_free(palette);
            }
            palette = internal;
        }
        memcpy(palette, builtPalette, sizeof(paletteStatic));
        free(builtPalette);
    }

    savePathAvailable = false;
    savePathCopy[0] = '\0';
    saveHashValid = false;
    if (savePath != NULL && savePath[0] != '\0') {
        strncpy(savePathCopy, savePath, sizeof(savePathCopy) - 1);
        savePathCopy[sizeof(savePathCopy) - 1] = '\0';
        savePathAvailable = true;
        rom_loadsram(savePathCopy);
        nes_t* loaded = nes_getptr();
        rom_t* cart = loaded != NULL ? loaded->cart : NULL;
        if (cart != NULL && cart->battery && cart->prg_ram_banks > 0 && cart->prg_ram != NULL) {
            saveHash = hashSaveRam(cart->prg_ram, (size_t)cart->prg_ram_banks * ROM_PRG_BANK_SIZE);
            saveHashValid = true;
        }
    }

    /* nes_reset() clears the video buffer pointer; restore it before the warm-up frames. */
    nes_setvidbuf(vidbuf);
    blitTarget = NULL;
    nes_emulate(false);
    nes_emulate(false);
    return true;
}

void nofrendo_core_set_pad(uint8_t buttons) {
    input_update(0, buttons);
}

void nofrendo_core_set_palette(uint8_t palette_index) {
    if (palette_index >= NES_PALETTE_COUNT) {
        palette_index = NES_PALETTE_PVM;
    }
    uint16_t* built = (uint16_t*)nofrendo_buildpalette((nespal_t)palette_index, 16);
    if (built != NULL) {
        memcpy(palette, built, sizeof(paletteStatic));
        free(built);
    }
}

void nofrendo_core_run_frame(bool draw, uint16_t* framebuffer) {
    blitTarget = draw ? framebuffer : NULL;
    nes_setvidbuf(vidbuf);
    nes_emulate(draw && framebuffer != NULL);
    blitTarget = NULL;
}

const int16_t* nofrendo_core_audio(size_t* frames) {
    nes_t* nes = nes_getptr();
    if (nes == NULL || nes->apu == NULL) {
        if (frames != NULL) {
            *frames = 0;
        }
        return NULL;
    }
    if (frames != NULL) {
        *frames = (size_t)nes->apu->samples_per_frame;
    }
    return (const int16_t*)nes->apu->buffer;
}

int nofrendo_core_refresh_rate(void) {
    nes_t* nes = nes_getptr();
    return (nes != NULL && nes->refresh_rate > 0) ? nes->refresh_rate : 60;
}

bool nofrendo_core_is_pal(void) {
    nes_t* nes = nes_getptr();
    return nes != NULL && nes->system == SYS_NES_PAL;
}

bool nofrendo_core_save_state(const char* path) {
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    char tmpPath[260] = {};
    const int written = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
    if (written <= 0 || (size_t)written >= sizeof(tmpPath)) {
        return false;
    }
    if (state_save(tmpPath) != 0) {
        remove(tmpPath);
        return false;
    }
    if (rename(tmpPath, path) != 0) {
        remove(path);
        if (rename(tmpPath, path) != 0) {
            remove(tmpPath);
            return false;
        }
    }
    return true;
}

bool nofrendo_core_load_state(const char* path) {
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    if (state_load(path) != 0) {
        return false;
    }
    nes_setvidbuf(vidbuf);
    blitTarget = NULL;
    saveHashValid = false;
    return true;
}

void nofrendo_core_shutdown(void) {
    if (savePathAvailable) {
        nofrendo_core_flush_save();
        savePathAvailable = false;
    }
    saveHashValid = false;
    if (palette != paletteStatic) {
        memory_free(palette);
        palette = paletteStatic;
    }
    blitTarget = NULL;
    nes_shutdown();
}
