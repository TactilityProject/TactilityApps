// SPDX-License-Identifier: GPL-3.0-only
/* PokeMini (Pokemon Mini) core integration for RetroLab.
 * PokeMini is GPL-3.0-or-later (JustBurn). See third_party/README.md. */
#include "pokemini_core.h"

#include <retrolab/hal.h>

#include <tactility/memory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "PokeMini.h"
#include "Hardware.h"
#include "Joystick.h"
#include "CommandLine.h"
#include "MinxAudio.h"
#include "MinxIO.h"
#include "Video.h"
#include "MinxLCD.h"

#define STATE_FORMAT_SIZE 44014
#define OUTPUT_SAMPLE_RATE 44100
#define OUTPUT_SAMPLES_PER_FRAME 735 /* 44100 / 60 */

typedef struct {
    char magic[4];
    uint32_t version;
    uint32_t payload_size;
} PokeMiniStateHeader;

static bool gInitialized = false;
static char gSavePath[256] = {};
static bool gSaveAvailable = false;
static uint32_t gSaveHash = 0;
static bool gSaveHashValid = false;
static uint8_t* gRomData = NULL;

/* The real handheld runs at 72 Hz; on a 60 Hz display we emulate 6 frames for every
 * 5 presented frames (the same scheme as PokeMini's 60Hz libretro mode). */
static uint8_t gHzCounter = 0;
static uint8_t gHzIndex = 0;
static bool gExtraFramePending = true;
static int16_t gAudioOut[OUTPUT_SAMPLES_PER_FRAME * 2];
static size_t gAudioOutFrames = 0;
static int16_t gAudioMono[2048];
static size_t gAudioMonoCount = 0;

/* 96x64 native LCD, nearest-neighbour to 240x160 (2.5x), centered in a 256x192 frame.
 * The 256x192 frame keeps the shared pause menu readable and matches the Sega/NES cadence. */
static void drawVideo240x160(uint16_t* screen, int pitchW) {
    const int offX = (POKEMINI_FRAME_WIDTH - 240) / 2;
    const int offY = (POKEMINI_FRAME_HEIGHT - 160) / 2;
    for (int y = 0; y < POKEMINI_FRAME_HEIGHT; y++) {
        uint16_t* dst = screen + y * pitchW;
        if (y < offY || y >= offY + 160) {
            memset(dst, 0, (size_t)POKEMINI_FRAME_WIDTH * sizeof(uint16_t));
            continue;
        }
        const int srcY = ((y - offY) * 64) / 160;
        const uint8_t* src = LCDPixelsA + srcY * 96;
        for (int x = 0; x < POKEMINI_FRAME_WIDTH; x++) {
            if (x < offX || x >= offX + 240) {
                dst[x] = 0;
            } else {
                dst[x] = VidPalette16[src[((x - offX) * 96) / 240]];
            }
        }
    }
}

static TPokeMini_DrawVideo16 getVideo16(int filter, int lcdmode) {
    (void)filter;
    (void)lcdmode;
    return drawVideo240x160;
}

static TPokeMini_DrawVideo32 getVideo32(int filter, int lcdmode) {
    (void)filter;
    (void)lcdmode;
    return NULL;
}

static TPokeMini_VideoSpec gVideoSpec = {
    1, 1, getVideo16, getVideo32
};

static void* allocExternal(size_t bytes) {
    const struct MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    void* ptr = memory_alloc_with_policy(bytes, &policy);
    if (ptr == NULL) {
        ptr = malloc(bytes);
    }
    return ptr;
}

static uint32_t hashEeprom(const uint8_t* data) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < 8192; i++) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

static bool writeAllAtomic(const char* path, const uint8_t* data, size_t size) {
    if (path == NULL || path[0] == '\0') {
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
    if (rename(tmpPath, path) != 0) {
        remove(path);
        if (rename(tmpPath, path) != 0) {
            remove(tmpPath);
            return false;
        }
    }
    return true;
}

static void updateSaveHash(void) {
    if (EEPROM != NULL) {
        gSaveHash = hashEeprom(EEPROM);
        gSaveHashValid = true;
    }
}

static bool loadRomFile(const char* romPath, int* errorOut) {
    FILE* file = fopen(romPath, "rb");
    if (file == NULL) {
        if (errorOut) *errorOut = 2;
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        if (errorOut) *errorOut = 2;
        return false;
    }
    const long sizeLong = ftell(file);
    if (sizeLong <= 0x2100 || sizeLong > 0x200000) {
        fclose(file);
        if (errorOut) *errorOut = 3;
        return false;
    }
    const int size = (int)sizeLong;
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        if (errorOut) *errorOut = 2;
        return false;
    }
    const int mask = GetMultiple2Mask(size);
    const size_t allocSize = (size_t)mask + 1;
    uint8_t* rom = (uint8_t*)allocExternal(allocSize);
    if (rom == NULL) {
        fclose(file);
        if (errorOut) *errorOut = 4;
        return false;
    }
    memset(rom, 0xFF, allocSize);
    const size_t read = fread(rom, 1, (size_t)size, file);
    fclose(file);
    if (read != (size_t)size) {
        memory_free(rom);
        if (errorOut) *errorOut = 2;
        return false;
    }

    gRomData = rom;
    PM_ROM = rom;
    PM_ROM_Mask = mask;
    PM_ROM_Size = (int)allocSize;
    PM_ROM_Alloc = 0;
    PokeMini_FreeColorInfo();
    NewMulticart();
    return true;
}

bool pokemini_core_init(const char* romPath, const char* savePath, int* errorOut) {
    if (errorOut != NULL) *errorOut = 0;
    if (romPath == NULL) {
        if (errorOut) *errorOut = 1;
        return false;
    }

    CommandLineInit();
    CommandLine.forcefreebios = 1;
    CommandLine.bios_file[0] = '\0';
    CommandLine.eeprom_file[0] = '\0';
    CommandLine.lcdmode = LCDMODE_ANALOG;
    CommandLine.lcdfilter = PokeMini_NoFilter;
    CommandLine.palette = 0;
    CommandLine.sound = MINX_AUDIO_GENERATED;
    CommandLine.piezofilter = 0;
    CommandLine.updatertc = 2;
    CommandLine.multicart = 0;

    gSaveAvailable = savePath != NULL && savePath[0] != '\0';
    if (gSaveAvailable) {
        strncpy(gSavePath, savePath, sizeof(gSavePath) - 1);
        gSavePath[sizeof(gSavePath) - 1] = '\0';
    } else {
        gSavePath[0] = '\0';
    }
    gSaveHashValid = false;

    if (!PokeMini_Create(0, 4096)) {
        if (errorOut) *errorOut = 5;
        return false;
    }
    PokeMini_VideoPalette_Init(PokeMini_BGR16, 0);
    PokeMini_VideoPalette_Index(0, NULL, 64, 0);
    if (!PokeMini_SetVideo(&gVideoSpec, 16, PokeMini_NoFilter, CommandLine.lcdmode)) {
        if (errorOut) *errorOut = 6;
        PokeMini_VideoPalette_Free();
        PokeMini_Destroy();
        return false;
    }
    PokeMini_SetLCDMode(CommandLine.lcdmode);
    MinxAudio_ChangeEngine(CommandLine.sound);
    PokeMini_ApplyChanges();

    if (!loadRomFile(romPath, errorOut)) {
        PokeMini_VideoPalette_Free();
        PokeMini_Destroy();
        if (gRomData != NULL) {
            memory_free(gRomData);
            gRomData = NULL;
            PM_ROM = NULL;
        }
        return false;
    }

    MinxIO_FormatEEPROM();
    if (gSaveAvailable && EEPROM != NULL) {
        FILE* file = fopen(gSavePath, "rb");
        if (file != NULL) {
            if (fread(EEPROM, 1, 8192, file) != 8192) {
                MinxIO_FormatEEPROM();
            }
            fclose(file);
        }
    }
    PokeMini_Reset(0);
    updateSaveHash();

    gHzCounter = 0;
    gHzIndex = 0;
    gExtraFramePending = true;
    gAudioOutFrames = 0;
    gAudioMonoCount = 0;
    gInitialized = true;
    return true;
}

void pokemini_core_set_keys(uint32_t keys) {
    if (!gInitialized) {
        return;
    }
    const bool combo = (keys & (RG_KEY_START | RG_KEY_SELECT)) == (RG_KEY_START | RG_KEY_SELECT);
    JoystickButtonsEvent(10, (keys & RG_KEY_UP) != 0);
    JoystickButtonsEvent(11, (keys & RG_KEY_DOWN) != 0);
    JoystickButtonsEvent(4, (keys & RG_KEY_LEFT) != 0);
    JoystickButtonsEvent(5, (keys & RG_KEY_RIGHT) != 0);
    JoystickButtonsEvent(1, (keys & RG_KEY_A) != 0);
    JoystickButtonsEvent(2, (keys & RG_KEY_B) != 0);
    /* Start = C, Select = Power, Start+Select = Shake. */
    JoystickButtonsEvent(7, !combo && (keys & RG_KEY_START) != 0);
    JoystickButtonsEvent(9, !combo && (keys & RG_KEY_SELECT) != 0);
    JoystickButtonsEvent(6, combo);
}

void pokemini_core_run_frame(bool draw, uint16_t* framebuffer) {
    if (!gInitialized) {
        return;
    }

    const int frames = gExtraFramePending ? 2 : 1;
    gExtraFramePending = false;
    for (int f = 0; f < frames; f++) {
        PokeMini_EmulateFrame();
        static const uint16_t kSamplesPer72[2] = { 612, 613 };
        const size_t samples = kSamplesPer72[gHzIndex];
        gHzIndex = (uint8_t)(gHzIndex ^ 1);
        if (gAudioMonoCount + samples <= sizeof(gAudioMono) / sizeof(gAudioMono[0])) {
            MinxAudio_GetSamplesS16Ch(gAudioMono + gAudioMonoCount, (int)samples, 1);
            gAudioMonoCount += samples;
        }
    }

    gHzCounter++;
    size_t framesToRead = OUTPUT_SAMPLES_PER_FRAME;
    if (gHzCounter >= 5) {
        framesToRead = gAudioMonoCount;
        gHzCounter = 0;
        gExtraFramePending = true;
    }
    if (framesToRead > gAudioMonoCount) {
        framesToRead = gAudioMonoCount;
    }
    if (framesToRead > OUTPUT_SAMPLES_PER_FRAME) {
        framesToRead = OUTPUT_SAMPLES_PER_FRAME;
    }
    for (size_t i = 0; i < framesToRead; i++) {
        const int16_t sample = gAudioMono[i];
        gAudioOut[i * 2] = sample;
        gAudioOut[i * 2 + 1] = sample;
    }
    gAudioOutFrames = framesToRead;
    if (framesToRead < gAudioMonoCount) {
        memmove(gAudioMono, gAudioMono + framesToRead, (gAudioMonoCount - framesToRead) * sizeof(int16_t));
        gAudioMonoCount -= framesToRead;
    } else {
        gAudioMonoCount = 0;
    }

    if (draw && framebuffer != NULL) {
        drawVideo240x160(framebuffer, POKEMINI_FRAME_WIDTH);
    }
}

const int16_t* pokemini_core_audio(size_t* frames) {
    if (frames != NULL) {
        *frames = gAudioOutFrames;
    }
    return gAudioOut;
}

bool pokemini_core_flush_save(void) {
    if (!gInitialized || !gSaveAvailable || EEPROM == NULL) {
        return false;
    }
    const uint32_t hash = hashEeprom(EEPROM);
    if (gSaveHashValid && hash == gSaveHash) {
        return true;
    }
    if (!writeAllAtomic(gSavePath, EEPROM, 8192)) {
        return false;
    }
    gSaveHash = hash;
    gSaveHashValid = true;
    return true;
}

bool pokemini_core_save_state(const char* path) {
    if (!gInitialized || path == NULL || path[0] == '\0') {
        return false;
    }
    uint8_t* payload = (uint8_t*)allocExternal(STATE_FORMAT_SIZE);
    if (payload == NULL) {
        return false;
    }
    if (!PokeMini_SaveSSStream(payload, STATE_FORMAT_SIZE)) {
        memory_free(payload);
        return false;
    }

    char tmpPath[260] = {};
    const int written = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
    if (written <= 0 || (size_t)written >= sizeof(tmpPath)) {
        memory_free(payload);
        return false;
    }
    FILE* file = fopen(tmpPath, "wb");
    if (file == NULL) {
        memory_free(payload);
        return false;
    }
    PokeMiniStateHeader header = { { 'R', 'P', 'M', '1' }, 1, STATE_FORMAT_SIZE };
    bool ok = fwrite(&header, sizeof(header), 1, file) == 1 &&
              fwrite(payload, 1, STATE_FORMAT_SIZE, file) == STATE_FORMAT_SIZE;
    if (fflush(file) != 0) ok = false;
    if (fclose(file) != 0) ok = false;
    memory_free(payload);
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

bool pokemini_core_load_state(const char* path) {
    if (!gInitialized || path == NULL || path[0] == '\0') {
        return false;
    }
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    PokeMiniStateHeader header = {};
    bool ok = fread(&header, sizeof(header), 1, file) == 1 &&
              memcmp(header.magic, "RPM1", 4) == 0 &&
              header.version == 1 && header.payload_size == STATE_FORMAT_SIZE;
    if (ok) {
        const long current = ftell(file);
        if (current < 0 || fseek(file, 0, SEEK_END) != 0) {
            ok = false;
        } else {
            ok = ftell(file) == (long)(sizeof(header) + STATE_FORMAT_SIZE);
        }
    }
    uint8_t* payload = NULL;
    if (ok) {
        payload = (uint8_t*)allocExternal(STATE_FORMAT_SIZE);
        if (payload == NULL) {
            ok = false;
        }
    }
    if (ok && (fseek(file, (long)sizeof(header), SEEK_SET) != 0 ||
               fread(payload, 1, STATE_FORMAT_SIZE, file) != STATE_FORMAT_SIZE)) {
        ok = false;
    }
    fclose(file);
    if (ok) {
        ok = PokeMini_LoadSSStream(payload, STATE_FORMAT_SIZE) != 0;
    }
    if (payload != NULL) {
        memory_free(payload);
    }
    if (ok) {
        gSaveHashValid = false;
        gHzCounter = 0;
        gHzIndex = 0;
        gExtraFramePending = true;
        gAudioMonoCount = 0;
        gAudioOutFrames = 0;
    }
    return ok;
}

void pokemini_core_shutdown(void) {
    if (!gInitialized) {
        return;
    }
    /* Let the virtual console settle so games that commit EEPROM on power-off save it. */
    for (int i = 0; i < 72 && MinxCPU.Status != MINX_STATUS_HALT; i++) {
        JoystickButtonsEvent(9, 1);
        PokeMini_EmulateFrame();
    }
    pokemini_core_flush_save();
    PokeMini_VideoPalette_Free();
    PokeMini_Destroy();
    if (gRomData != NULL) {
        memory_free(gRomData);
        gRomData = NULL;
        PM_ROM = NULL;
    }
    gInitialized = false;
    gSaveAvailable = false;
    gSavePath[0] = '\0';
    gSaveHash = 0;
    gSaveHashValid = false;
    gAudioOutFrames = 0;
    gAudioMonoCount = 0;
}
