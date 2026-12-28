// SPDX-License-Identifier: GPL-3.0-only
/* SMS Plus GX core adapter for RetroLab (Sega Master System / Game Gear).
 * SMS Plus GX is GPL-2.0-or-later; its Z80 and MAME PSG cores are BSD-3-Clause.
 * See third_party/README.md. */
#include "sega_core.h"

#include <retrolab/hal.h>

#include <tactility/memory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shared.h"
#include "sound/fmintf.h"
#include "state.h"

/* SMS Plus GX normally expects its frontend to provide these. */
t_config option;

static char gSavePath[256] = {};
static bool gSaveAvailable = false;
static uint32_t gSaveHash = 0;
static bool gSaveHashValid = false;
static bool gGgAspect43 = true;
static uint16_t* gSmsBitmap = NULL;
static bool gInitialized = false;
static bool gIsGg = false;
static bool gIsSg = false;
static int gFrameWidth = 256;
static int gFrameHeight = 240;

static void* allocExternal(size_t bytes) {
    const struct MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    void* ptr = memory_alloc_with_policy(bytes, &policy);
    if (ptr == NULL) {
        ptr = malloc(bytes);
    }
    return ptr;
}

static bool hasExtension(const char* path, const char* extension) {
    if (path == NULL || extension == NULL) {
        return false;
    }
    const size_t pathLen = strlen(path);
    const size_t extLen = strlen(extension);
    if (pathLen < extLen) {
        return false;
    }
    const char* tail = path + pathLen - extLen;
    for (size_t i = 0; i < extLen; i++) {
        char a = tail[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != extension[i]) {
            return false;
        }
    }
    return true;
}

static uint32_t hashSram(const uint8_t* sram) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < 0x8000; i++) {
        hash ^= sram[i];
        hash *= 16777619u;
    }
    return hash;
}

static bool writeSaveAtomic(const uint8_t* data, size_t size) {
    char tmpPath[260] = {};
    const int written = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", gSavePath);
    if (written <= 0 || (size_t)written >= sizeof(tmpPath)) {
        return false;
    }
    FILE* file = fopen(tmpPath, "wb");
    if (file == NULL) {
        return false;
    }
    bool ok = fwrite(data, 1, size, file) == size;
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
    if (rename(tmpPath, gSavePath) != 0) {
        remove(gSavePath);
        if (rename(tmpPath, gSavePath) != 0) {
            remove(tmpPath);
            return false;
        }
    }
    return true;
}

/* Battery-backed cartridge RAM (32 KiB used by the core's mappers). */
void system_manage_sram(uint8_t* sram, uint8_t slot_number, uint8_t mode) {
    if (sram == NULL || slot_number != SLOT_CART) {
        return;
    }
    if (mode == SRAM_LOAD) {
        memset(sram, 0, 0x8000);
        if (gSaveAvailable) {
            FILE* file = fopen(gSavePath, "rb");
            if (file != NULL) {
                (void)fread(sram, 1, 0x8000, file);
                fclose(file);
            }
        }
        gSaveHash = hashSram(sram);
        gSaveHashValid = true;
    } else if (mode == SRAM_SAVE) {
        if (!gSaveAvailable) {
            return;
        }
        const uint32_t hash = hashSram(sram);
        if (gSaveHashValid && hash == gSaveHash) {
            return;
        }
        bool anyNonZero = false;
        for (size_t i = 0; i < 0x8000; i++) {
            if (sram[i] != 0) {
                anyNonZero = true;
                break;
            }
        }
        if (!anyNonZero) {
            FILE* existing = fopen(gSavePath, "rb");
            if (existing == NULL) {
                return;
            }
            fclose(existing);
        }
        if (writeSaveAtomic(sram, 0x8000)) {
            gSaveHash = hash;
            gSaveHashValid = true;
        }
    }
}

bool sega_core_init(const char* romPath, const char* savePath, int* errorOut) {
    if (errorOut != NULL) {
        *errorOut = 0;
    }
    if (romPath == NULL) {
        if (errorOut != NULL) *errorOut = 1;
        return false;
    }

    memset(&option, 0, sizeof(option));
    option.fullscreen = 1;
    option.fullspeed = 1;
    option.spritelimit = 1;
    option.tms_pal = 2;
    option.fm = 1;
    option.sndrate = SOUND_FREQUENCY;
    option.soundlevel = 2;
    option.use_bios = 0;
    option.extra_gg = 0;
    // Force SG-1000 for .sg; SMS Plus GX also maps SG-1000 cartridges with MAPPER_NONE.
    option.console = hasExtension(romPath, "gg") ? 3 : hasExtension(romPath, "sg") ? 5 : 0;

    gSaveAvailable = savePath != NULL && savePath[0] != '\0';
    if (gSaveAvailable) {
        strncpy(gSavePath, savePath, sizeof(gSavePath) - 1);
        gSavePath[sizeof(gSavePath) - 1] = '\0';
    } else {
        gSavePath[0] = '\0';
    }
    gSaveHash = 0;
    gSaveHashValid = false;

    memset(&cart, 0, sizeof(cart));
    memset(&sms, 0, sizeof(sms));
    memset(&input, 0, sizeof(input));
    memset(&bios, 0, sizeof(bios));
    memset(&bitmap, 0, sizeof(bitmap));

    gSmsBitmap = (uint16_t*)allocExternal(VIDEO_WIDTH_SMS * 240 * sizeof(uint16_t));
    if (gSmsBitmap == NULL) {
        if (errorOut != NULL) *errorOut = 2;
        return false;
    }
    memset(gSmsBitmap, 0, VIDEO_WIDTH_SMS * 240 * sizeof(uint16_t));

    bitmap.width = VIDEO_WIDTH_SMS;
    bitmap.height = 240;
    bitmap.depth = 16;
    bitmap.data = (uint8_t*)gSmsBitmap;
    bitmap.pitch = VIDEO_WIDTH_SMS * sizeof(uint16_t);
    bitmap.viewport.w = VIDEO_WIDTH_SMS;
    bitmap.viewport.h = VIDEO_HEIGHT_SMS;
    bitmap.viewport.x = 0;
    bitmap.viewport.y = 0;

    if (!load_rom((char*)romPath)) {
        if (errorOut != NULL) *errorOut = 3;
        memory_free(gSmsBitmap);
        gSmsBitmap = NULL;
        return false;
    }

    gIsGg = sms.console == CONSOLE_GG;
    gIsSg = sms.console == CONSOLE_SG1000;
    // All systems use a 256x192 presentation frame. Game Gear's 160x144 content is stretched
    // to 4:3 by the copy below because the original GG LCD had non-square pixels (~4:3 DAR).
    gFrameWidth = VIDEO_WIDTH_SMS;
    gFrameHeight = VIDEO_HEIGHT_SMS;

    const size_t biosSize = cart.size > 0x100000 ? (size_t)cart.size : 0x100000;
    bios.rom = (uint8_t*)allocExternal(biosSize);
    if (bios.rom == NULL) {
        if (errorOut != NULL) *errorOut = 4;
        free_rom();
        memory_free(gSmsBitmap);
        gSmsBitmap = NULL;
        return false;
    }
    memset(bios.rom, 0, biosSize);
    bios.enabled = 0;

    system_poweron();
    gInitialized = true;
    return true;
}

bool sega_core_is_gg(void) { return gIsGg; }
bool sega_core_is_sg(void) { return gIsSg; }
bool sega_core_is_pal(void) { return sms.display == DISPLAY_PAL; }
int sega_core_frame_width(void) { return gFrameWidth; }
int sega_core_frame_height(void) { return gFrameHeight; }
uint32_t sega_core_frame_rate(void) { return sms.display == DISPLAY_PAL ? FPS_PAL : FPS_NTSC; }

void sega_core_set_pad(uint32_t keys) {
    uint8_t pad = 0;
    uint8_t system = 0;
    if (keys & RG_KEY_UP) pad |= INPUT_UP;
    if (keys & RG_KEY_DOWN) pad |= INPUT_DOWN;
    if (keys & RG_KEY_LEFT) pad |= INPUT_LEFT;
    if (keys & RG_KEY_RIGHT) pad |= INPUT_RIGHT;
    // Match Retro-Go/libretro convention: A = button 2, B = button 1.
    if (keys & RG_KEY_A) pad |= INPUT_BUTTON2;
    if (keys & RG_KEY_B) pad |= INPUT_BUTTON1;

    if (IS_GG) {
        if (keys & RG_KEY_START) system |= INPUT_START;
        if (keys & RG_KEY_SELECT) system |= INPUT_PAUSE;
    } else if (IS_SMS) {
        if (keys & RG_KEY_START) system |= INPUT_PAUSE;
        if (keys & RG_KEY_SELECT) system |= INPUT_START;
    } else {
        if (keys & RG_KEY_START) system |= INPUT_START;
        if (keys & RG_KEY_SELECT) system |= INPUT_PAUSE;
    }

    input.pad[0] = pad;
    input.pad[1] = 0;
    input.system = system;
}

static void copyFrame(uint16_t* framebuffer) {
    if (framebuffer == NULL || gSmsBitmap == NULL) {
        return;
    }
    const int viewW = (int)bitmap.viewport.w;
    const int viewH = (int)bitmap.viewport.h;
    const int viewX = (int)bitmap.viewport.x;
    if (viewW <= 0 || viewH <= 0 || viewX < 0 || viewX + viewW > VIDEO_WIDTH_SMS || viewH > 240) {
        return;
    }
    if (gIsGg && !gGgAspect43 && viewW <= gFrameWidth && viewH <= gFrameHeight) {
        // Square-ish Game Gear pixels: 1:1 160x144 centered in the 4:3 presentation frame.
        memset(framebuffer, 0, (size_t)gFrameWidth * gFrameHeight * sizeof(uint16_t));
        const int destX = (gFrameWidth - viewW) / 2;
        const int destY = (gFrameHeight - viewH) / 2;
        for (int y = 0; y < viewH; y++) {
            const uint16_t* src = gSmsBitmap + (size_t)y * VIDEO_WIDTH_SMS + viewX;
            uint16_t* dst = framebuffer + (size_t)(destY + y) * gFrameWidth + destX;
            memcpy(dst, src, (size_t)viewW * sizeof(uint16_t));
        }
        return;
    }
    if (gIsGg) {
        // Game Gear's original screen was closer to 4:3 than its 160x144 storage resolution.
        // Stretch the visible viewport to the same 256x192 frame used by SMS.
        for (int y = 0; y < gFrameHeight; y++) {
            int srcY = (y * viewH) / gFrameHeight;
            if (srcY >= viewH) {
                srcY = viewH - 1;
            }
            const uint16_t* src = gSmsBitmap + (size_t)srcY * VIDEO_WIDTH_SMS + viewX;
            uint16_t* dst = framebuffer + (size_t)y * gFrameWidth;
            int sx = 0;
            int accum = 0;
            for (int x = 0; x < gFrameWidth; x++) {
                dst[x] = src[sx];
                accum += viewW;
                while (accum >= gFrameWidth && sx + 1 < viewW) {
                    accum -= gFrameWidth;
                    sx++;
                }
            }
        }
        return;
    }

    int destX = 0;
    if (viewW < gFrameWidth) {
        destX = (gFrameWidth - viewW) / 2;
    }
    if (viewW > gFrameWidth) {
        return;
    }

    const int copyW = viewW;
    const bool scaleRows = viewH != gFrameHeight;
    const size_t rowBytes = (size_t)gFrameWidth * sizeof(uint16_t);
    if (destX > 0 || copyW < gFrameWidth) {
        memset(framebuffer, 0, (size_t)gFrameHeight * rowBytes);
    }

    for (int y = 0; y < gFrameHeight; y++) {
        int srcY = y;
        if (scaleRows) {
            srcY = (y * viewH) / gFrameHeight;
            if (srcY >= viewH) {
                srcY = viewH - 1;
            }
        }
        const uint16_t* src = gSmsBitmap + (size_t)srcY * VIDEO_WIDTH_SMS + viewX;
        uint16_t* dst = framebuffer + (size_t)y * gFrameWidth + destX;
        memcpy(dst, src, (size_t)copyW * sizeof(uint16_t));
    }
}

void sega_core_set_options(bool fm_enabled, bool sprite_limit, bool gg_aspect_43) {
    const bool fmChanged = (option.fm != 0) != fm_enabled;
    option.fm = fm_enabled ? 1 : 0;
    snd.fm_which = option.fm;
    option.spritelimit = sprite_limit ? 1 : 0;
    gGgAspect43 = gg_aspect_43;
    if (gInitialized && fmChanged) {
        FM_Reset();
    }
}

bool sega_core_flush_save(void) {
    if (!gInitialized || !gSaveAvailable) {
        return false;
    }
    const uint32_t hash = hashSram(cart.sram);
    if (gSaveHashValid && hash == gSaveHash) {
        return true;
    }
    system_manage_sram(cart.sram, SLOT_CART, SRAM_SAVE);
    return true;
}

typedef struct {
    char magic[4];
    uint32_t version;
    uint32_t payload_size;
} SegaStateHeader;

bool sega_core_save_state(const char* path) {
    if (!gInitialized || path == NULL || path[0] == '\0') {
        return false;
    }
    char tmpPath[260] = {};
    const int written = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
    if (written <= 0 || (size_t)written >= sizeof(tmpPath)) {
        return false;
    }
    FILE* file = fopen(tmpPath, "wb");
    if (file == NULL) {
        return false;
    }
    SegaStateHeader header = { { 'R', 'G', 'S', '1' }, 1, 0 };
    if (fwrite(&header, sizeof(header), 1, file) != 1) {
        fclose(file);
        remove(tmpPath);
        return false;
    }
    system_save_state(file);
    const long endPos = ftell(file);
    bool ok = !ferror(file) && endPos > (long)sizeof(header);
    if (ok) {
        header.payload_size = (uint32_t)(endPos - (long)sizeof(header));
        if (fseek(file, 0, SEEK_SET) != 0 || fwrite(&header, sizeof(header), 1, file) != 1) {
            ok = false;
        }
    }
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
    if (rename(tmpPath, path) != 0) {
        remove(path);
        if (rename(tmpPath, path) != 0) {
            remove(tmpPath);
            return false;
        }
    }
    return true;
}

bool sega_core_load_state(const char* path) {
    if (!gInitialized || path == NULL || path[0] == '\0') {
        return false;
    }
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    SegaStateHeader header = {};
    bool ok = fread(&header, sizeof(header), 1, file) == 1 &&
              memcmp(header.magic, "RGS1", 4) == 0 && header.version == 1 &&
              header.payload_size > 0x8000;
    if (ok) {
        const long current = ftell(file);
        if (current < 0 || fseek(file, 0, SEEK_END) != 0) {
            ok = false;
        } else {
            const long fileSize = ftell(file);
            ok = fileSize == (long)sizeof(header) + (long)header.payload_size;
        }
    }
    if (!ok || fseek(file, (long)sizeof(header), SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    system_load_state(file);
    fclose(file);
    gSaveHashValid = false;
    return true;
}

void sega_core_run_frame(bool draw, uint16_t* framebuffer) {
    if (!gInitialized) {
        return;
    }
    system_frame(draw ? 0 : 1);
    if (draw) {
        copyFrame(framebuffer);
    }
}

size_t sega_core_render_audio(const int16_t** samples) {
    if (samples != NULL) {
        *samples = NULL;
    }
    if (!gInitialized || !snd.enabled || snd.output == NULL || snd.sample_count <= 0) {
        return 0;
    }
    if (samples != NULL) {
        *samples = snd.output;
    }
    return (size_t)snd.sample_count;
}

void sega_core_shutdown(void) {
    if (gInitialized) {
        system_poweroff();
        system_shutdown();
        gInitialized = false;
    }
    if (bios.rom != NULL) {
        memory_free(bios.rom);
        bios.rom = NULL;
    }
    if (gSmsBitmap != NULL) {
        memory_free(gSmsBitmap);
        gSmsBitmap = NULL;
    }
    gSaveAvailable = false;
    gSavePath[0] = '\0';
    gSaveHash = 0;
    gSaveHashValid = false;
    gIsGg = false;
    gIsSg = false;
}
