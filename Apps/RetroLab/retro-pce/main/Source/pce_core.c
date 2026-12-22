// SPDX-License-Identifier: GPL-3.0-only
/* PCE-GO (PC Engine / TurboGrafx-16) adapter for RetroLab.
 * pce-go is derived from HuExpress (GPL-2.0-or-later); see third_party/README.md. */
#include "pce_core.h"

#include <retrolab/hal.h>

#include <tactility/memory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pce-go.h"
#include "pce.h"
#include "gfx.h"
#include "psg.h"

#define MAX_OUTPUT_AUDIO_FRAMES 368

static bool gInitialized = false;
static bool gDrawFrame = false;
/* 16 bytes of scratch precede row 0; each row stride already carries its own
 * 16-byte trailing scratch/shared margin (XBUF_WIDTH = max width + 16). */
static _Alignas(16) uint16_t gLineBuf[16 + OSD_GFX_CHUNK_LINES * XBUF_WIDTH];
static uint16_t* gDrawTarget = NULL;
static uint8_t gRowWritten[PCE_FRAME_HEIGHT];
static int gScreenWidth = PCE_FRAME_WIDTH;
static int gScreenHeight = PCE_FRAME_HEIGHT;
static uint32_t gJoypad = 0;
static int16_t gAudioOut[MAX_OUTPUT_AUDIO_FRAMES * 2];
static size_t gAudioOutFrames = 0;
static uint32_t gAudioAccum = 0;

static void* allocExternal(size_t bytes) {
    const struct MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    void* ptr = memory_alloc_with_policy(bytes, &policy);
    if (ptr == NULL) {
        ptr = malloc(bytes);
    }
    return ptr;
}

void* osd_malloc(size_t size) {
    return allocExternal(size == 0 ? 1 : size);
}

void* osd_calloc(size_t count, size_t size) {
    if (count != 0 && size > SIZE_MAX / count) {
        return NULL;
    }
    const size_t total = count * size;
    void* ptr = osd_malloc(total);
    if (ptr != NULL) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void osd_free(void* ptr) {
    if (ptr != NULL) {
        memory_free(ptr);
    }
}

uint16_t* osd_gfx_framebuffer(int width, int height) {
    if (width > 0) {
        gScreenWidth = width;
    }
    if (height > 0) {
        gScreenHeight = height;
    }
    return gDrawFrame ? (gLineBuf + 16) : NULL;
}

void osd_gfx_present_lines(int first_line, int line_count, const uint16_t* buffer, int pitch) {
    if (!gDrawFrame || gDrawTarget == NULL || buffer == NULL || line_count <= 0) {
        return;
    }
    int srcW = gScreenWidth;
    int srcH = gScreenHeight;
    if (srcW <= 0) srcW = PCE_FRAME_WIDTH;
    if (srcH <= 0) srcH = PCE_FRAME_HEIGHT;
    if (srcW > XBUF_WIDTH) srcW = XBUF_WIDTH;
    if (srcH > XBUF_HEIGHT) srcH = XBUF_HEIGHT;

    for (int y = 0; y < PCE_FRAME_HEIGHT; y++) {
        int sy = (y * srcH) / PCE_FRAME_HEIGHT;
        if (sy >= srcH) sy = srcH - 1;
        if (sy < first_line || sy >= first_line + line_count) {
            continue;
        }
        const uint16_t* srcRow = buffer + (size_t)(sy - first_line) * (size_t)pitch;
        uint16_t* dst = gDrawTarget + (size_t)y * PCE_FRAME_WIDTH;
        if (srcW == PCE_FRAME_WIDTH) {
            memcpy(dst, srcRow, (size_t)PCE_FRAME_WIDTH * sizeof(uint16_t));
        } else {
            for (int x = 0; x < PCE_FRAME_WIDTH; x++) {
                int sx = (x * srcW) / PCE_FRAME_WIDTH;
                if (sx >= srcW) sx = srcW - 1;
                dst[x] = srcRow[sx];
            }
        }
        gRowWritten[y] = 1;
    }
}

void osd_vsync(void) {
}

void osd_input_read(uint8_t joypads[8]) {
    if (joypads != NULL) {
        joypads[0] = (uint8_t)gJoypad;
        for (int i = 1; i < 8; i++) {
            joypads[i] = 0;
        }
    }
}

bool pce_core_init(const char* romPath, int* errorOut) {
    if (errorOut != NULL) *errorOut = 0;
    if (romPath == NULL) {
        if (errorOut) *errorOut = 1;
        return false;
    }

    memset(gLineBuf, 0, sizeof(gLineBuf));

    if (InitPCE(PCE_SAMPLE_RATE, true) != 0) {
        if (errorOut) *errorOut = 3;
        return false;
    }

    FILE* file = fopen(romPath, "rb");
    if (file == NULL) {
        if (errorOut) *errorOut = 5;
        ShutdownPCE();
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        if (errorOut) *errorOut = 5;
        ShutdownPCE();
        return false;
    }
    const long sizeLong = ftell(file);
    if (sizeLong < 0x2000 || sizeLong > 0x1000000) {
        fclose(file);
        if (errorOut) *errorOut = 6;
        ShutdownPCE();
        return false;
    }
    const size_t size = (size_t)sizeLong;
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        if (errorOut) *errorOut = 5;
        ShutdownPCE();
        return false;
    }
    uint8_t* data = (uint8_t*)osd_malloc(size);
    if (data == NULL || fread(data, 1, size, file) != size) {
        if (data != NULL) osd_free(data);
        fclose(file);
        if (errorOut) *errorOut = 7;
        ShutdownPCE();
        return false;
    }
    fclose(file);

    if (LoadCard(data, size) != 0) {
        osd_free(data);
        if (errorOut) *errorOut = 8;
        ShutdownPCE();
        return false;
    }

    memset(PCE.Joypad.regs, 0, sizeof(PCE.Joypad.regs));
    gJoypad = 0;
    gDrawFrame = true;
    gScreenWidth = 256;
    gScreenHeight = 240;
    gAudioOutFrames = 0;
    gAudioAccum = 0;
    gInitialized = true;
    return true;
}

void pce_core_set_keys(uint32_t keys) {
    uint32_t joypad = 0;
    if (keys & RG_KEY_UP) joypad |= JOY_UP;
    if (keys & RG_KEY_DOWN) joypad |= JOY_DOWN;
    if (keys & RG_KEY_LEFT) joypad |= JOY_LEFT;
    if (keys & RG_KEY_RIGHT) joypad |= JOY_RIGHT;
    if (keys & RG_KEY_A) joypad |= JOY_A;
    if (keys & RG_KEY_B) joypad |= JOY_B;
    if (keys & RG_KEY_START) joypad |= JOY_RUN;
    if (keys & RG_KEY_SELECT) joypad |= JOY_SELECT;
    gJoypad = joypad;
    if (gInitialized) {
        PCE.Joypad.regs[0] = (uint8_t)gJoypad;
    }
}

void pce_core_run_frame(bool draw, uint16_t* framebuffer) {
    if (!gInitialized) {
        return;
    }
    const bool render = draw && framebuffer != NULL;
    if (render) {
        memset(gRowWritten, 0, sizeof(gRowWritten));
    }
    gDrawTarget = render ? framebuffer : NULL;
    gDrawFrame = render;
    PCE.Joypad.regs[0] = (uint8_t)gJoypad;
    pce_run();
    if (render) {
        for (int y = 0; y < PCE_FRAME_HEIGHT; y++) {
            if (!gRowWritten[y]) {
                memset(framebuffer + (size_t)y * PCE_FRAME_WIDTH, 0, (size_t)PCE_FRAME_WIDTH * sizeof(uint16_t));
            }
        }
    }
    gDrawFrame = false;
    gDrawTarget = NULL;

    gAudioAccum += PCE_SAMPLE_RATE;
    size_t audioFrames = gAudioAccum / 60;
    gAudioAccum %= 60;
    if (audioFrames > MAX_OUTPUT_AUDIO_FRAMES) {
        audioFrames = MAX_OUTPUT_AUDIO_FRAMES;
    }
    if (audioFrames > 0) {
        psg_update(gAudioOut, audioFrames, 0xFF);
    }
    gAudioOutFrames = audioFrames;
}

const int16_t* pce_core_audio(size_t* frames) {
    if (frames != NULL) {
        *frames = gAudioOutFrames;
    }
    return gAudioOut;
}

bool pce_core_save_state(const char* path) {
    if (!gInitialized || path == NULL || path[0] == '\0') {
        return false;
    }
    char tmpPath[260] = {};
    const int written = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
    if (written <= 0 || (size_t)written >= sizeof(tmpPath)) {
        return false;
    }
    if (SaveState(tmpPath) != 0) {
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

bool pce_core_load_state(const char* path) {
    if (!gInitialized || path == NULL || path[0] == '\0') {
        return false;
    }
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    char magic[8] = {};
    const bool headerOk = fread(magic, 1, sizeof(magic), file) == sizeof(magic) &&
                          memcmp(magic, "PCE_V010", 8) == 0;
    bool sizeOk = false;
    if (headerOk) {
        if (fseek(file, 0, SEEK_END) == 0) {
            const long size = ftell(file);
            sizeOk = size >= 8 && size <= 512 * 1024;
        }
    }
    fclose(file);
    if (!headerOk || !sizeOk) {
        return false;
    }
    if (LoadState(path) != 0) {
        return false;
    }
    gAudioAccum = 0;
    gAudioOutFrames = 0;
    return true;
}

void pce_core_shutdown(void) {
    if (!gInitialized) {
        return;
    }
    ShutdownPCE();
    gInitialized = false;
    gDrawFrame = false;
    gDrawTarget = NULL;
    gJoypad = 0;
    gAudioOutFrames = 0;
}
