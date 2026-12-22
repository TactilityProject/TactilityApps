// SPDX-License-Identifier: GPL-3.0-only
/* Walnut-CGB core integration for RetroLab Game Boy / Game Boy Color.
 * Walnut-CGB and miniGB APU are MIT licensed (see third_party/walnut). */
#include "walnut_core.h"

#include <tactility/memory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef AUDIO_SAMPLE_RATE
#define AUDIO_SAMPLE_RATE 22050
#endif
#ifndef MINIGB_APU_AUDIO_FORMAT_S16SYS
#define MINIGB_APU_AUDIO_FORMAT_S16SYS
#endif

#include "minigb_apu.h"

static struct minigb_apu_ctx gApu;

uint8_t audio_read(uint16_t addr) {
    return minigb_apu_audio_read(&gApu, addr);
}

void audio_write(uint16_t addr, uint8_t val) {
    minigb_apu_audio_write(&gApu, addr, val);
}

/* Walnut-CGB configuration. Kept before the header include. */
#define ENABLE_SOUND 1
#ifndef ENABLE_LCD
#define ENABLE_LCD 1
#endif
#define WALNUT_GB_12_COLOUR 1
#define WALNUT_FULL_GBC_SUPPORT 1
#define WALNUT_GB_DIRECT_CALLBACKS 1
#include "walnut_cgb.h"

static uint8_t* gRom = NULL;
static size_t gRomSize = 0;
static uint8_t* gCartRam = NULL;
static size_t gSaveSize = 0;
static uint16_t* gFramebuffer = NULL;
static char gSavePath[256] = {};
static bool gSaveAvailable = false;
static bool gSaveDirty = false;
static bool gHadError = false;
static struct gb_s gGb;

/* DMG shade palettes, lightest to darkest. Persistent mode keeps these in mutable storage so
 * the pause menu can switch palettes without restarting the core. */
static const uint32_t gDmgPaletteSource[8][4] = {
    /* GREEN (default) */
    { 0x7B8210u, 0x5A7942u, 0x39594Au, 0x294139u },
    /* GRAY */
    { 0xFFFFFFu, 0xAAAAAAu, 0x555555u, 0x000000u },
    /* POCKET */
    { 0xD5D7C3u, 0xA1A88Eu, 0x656B59u, 0x2C3028u },
    /* CONTRAST */
    { 0xF8F8D8u, 0xA8C060u, 0x3C6428u, 0x000000u },
    /* LIME */
    { 0xE8F8D0u, 0xA0C870u, 0x588038u, 0x203818u },
    /* BLUE */
    { 0xE0F0FFu, 0x90B8E0u, 0x4870A8u, 0x102040u },
    /* AMBER */
    { 0xFFF0C0u, 0xE0A860u, 0x905020u, 0x301000u },
    /* MINT */
    { 0xE0FFF0u, 0x90D8B0u, 0x488870u, 0x102820u },
};
static uint16_t gDmgPalette[4] = {};

static uint16_t rgb888ToRgb565(uint32_t rgb) {
    return (uint16_t)(((rgb >> 8) & 0xF800u) | ((rgb >> 5) & 0x07E0u) | ((rgb >> 3) & 0x001Fu));
}

static uint8_t gb_rom_read(struct gb_s* gb, const uint_fast32_t addr) {
    (void)gb;
    return (addr < gRomSize) ? gRom[addr] : 0xFF;
}

static uint16_t gb_rom_read_16bit(struct gb_s* gb, const uint_fast32_t addr) {
    (void)gb;
    if (addr + 1 >= gRomSize) {
        return 0xFFFF;
    }
    const uint8_t* src = &gRom[addr];
    if (((uintptr_t)src & 1u) != 0) {
        return (uint16_t)src[0] | ((uint16_t)src[1] << 8);
    }
    uint16_t value;
    memcpy(&value, src, sizeof(value));
    return value;
}

static uint32_t gb_rom_read_32bit(struct gb_s* gb, const uint_fast32_t addr) {
    (void)gb;
    if (addr + 3 >= gRomSize) {
        return 0xFFFFFFFFu;
    }
    const uint8_t* src = &gRom[addr];
    if (((uintptr_t)src & 3u) != 0) {
        return (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
               ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
    }
    uint32_t value;
    memcpy(&value, src, sizeof(value));
    return value;
}

static uint8_t gb_cart_ram_read(struct gb_s* gb, const uint_fast32_t addr) {
    (void)gb;
    return (gCartRam != NULL && addr < gSaveSize) ? gCartRam[addr] : 0;
}

static void gb_cart_ram_write(struct gb_s* gb, const uint_fast32_t addr, const uint8_t val) {
    (void)gb;
    if (gCartRam != NULL && addr < gSaveSize) {
        gCartRam[addr] = val;
        gSaveDirty = true;
    }
}

static void gb_error(struct gb_s* gb, const enum gb_error_e error, const uint16_t val) {
    (void)gb;
    (void)error;
    (void)val;
    gHadError = true;
}

static void lcd_draw_line(struct gb_s* gb, const uint8_t pixels[160], const uint_fast8_t line) {
    if (gFramebuffer == NULL || line >= LCD_HEIGHT) {
        return;
    }
    uint16_t* row = gFramebuffer + (size_t)line * LCD_WIDTH;
    if (gb->cgb.cgbMode) {
        for (int x = 0; x < LCD_WIDTH; x++) {
            row[x] = gb->cgb.fixPalette[pixels[x]];
        }
    } else {
        for (int x = 0; x < LCD_WIDTH; x++) {
            row[x] = gDmgPalette[pixels[x] & 0x03u];
        }
    }
}

bool walnut_core_init(const char* romPath, const char* savePath, uint16_t* framebuffer, int* errorOut) {
    if (romPath == NULL || framebuffer == NULL) {
        return false;
    }
    gFramebuffer = framebuffer;
    walnut_core_set_dmg_palette(0);
    gHadError = false;
    gSaveDirty = false;
    gCartRam = NULL;
    gSaveSize = 0;
    gSaveAvailable = false;
    gSavePath[0] = '\0';

    FILE* file = fopen(romPath, "rb");
    if (file == NULL) {
        return false;
    }
    fseek(file, 0, SEEK_END);
    const long fileSize = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (fileSize <= 0) {
        fclose(file);
        return false;
    }
    const struct MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 4 };
    gRom = (uint8_t*)memory_alloc_with_policy((size_t)fileSize, &policy);
    if (gRom == NULL) {
        gRom = (uint8_t*)malloc((size_t)fileSize);
    }
    if (gRom == NULL) {
        fclose(file);
        return false;
    }
    gRomSize = (size_t)fileSize;
    const size_t read = fread(gRom, 1, gRomSize, file);
    fclose(file);
    if (read != gRomSize) {
        memory_free(gRom);
        gRom = NULL;
        return false;
    }

    const enum gb_init_error_e initError = gb_init(
        &gGb,
        &gb_rom_read,
        &gb_rom_read_16bit,
        &gb_rom_read_32bit,
        &gb_cart_ram_read,
        &gb_cart_ram_write,
        &gb_error,
        NULL
    );
    if (errorOut != NULL) {
        *errorOut = (int)initError;
    }
    if (initError != GB_INIT_NO_ERROR) {
        memory_free(gRom);
        gRom = NULL;
        return false;
    }

    if (gb_get_save_size_s(&gGb, &gSaveSize) == 0 && gSaveSize > 0) {
        const struct MemoryPolicy savePolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 4 };
        gCartRam = (uint8_t*)memory_alloc_with_policy(gSaveSize, &savePolicy);
        if (gCartRam == NULL) {
            gCartRam = (uint8_t*)malloc(gSaveSize);
        }
        if (gCartRam != NULL) {
            memset(gCartRam, 0, gSaveSize);
            if (savePath != NULL && savePath[0] != '\0') {
                strncpy(gSavePath, savePath, sizeof(gSavePath) - 1);
                gSaveAvailable = true;
                FILE* saveFile = fopen(savePath, "rb");
                if (saveFile != NULL) {
                    const size_t got = fread(gCartRam, 1, gSaveSize, saveFile);
                    (void)got;
                    fclose(saveFile);
                }
            }
        }
    }

    minigb_apu_audio_init(&gApu);
#if ENABLE_LCD
    gb_init_lcd(&gGb, &lcd_draw_line);
#endif
    gGb.direct.interlace = 0;
    gGb.direct.joypad = 0xFF;
    return true;
}

void walnut_core_set_framebuffer(uint16_t* framebuffer) {
    gFramebuffer = framebuffer;
}

void walnut_core_set_dmg_palette(uint8_t paletteIndex) {
    if (paletteIndex >= 8) {
        paletteIndex = 0;
    }
    for (int i = 0; i < 4; i++) {
        gDmgPalette[i] = rgb888ToRgb565(gDmgPaletteSource[paletteIndex][i]);
    }
}

void walnut_core_set_pad(uint8_t buttons) {
    gGb.direct.joypad = (uint8_t)~buttons;
}

void walnut_core_set_rtc(int yday, int hour, int minute, int second) {
    struct tm timeinfo;
    memset(&timeinfo, 0, sizeof(timeinfo));
    timeinfo.tm_yday = yday;
    timeinfo.tm_hour = hour;
    timeinfo.tm_min = minute;
    timeinfo.tm_sec = second;
    gb_set_rtc(&gGb, &timeinfo);
}

void walnut_core_run_frame(void) {
    gb_run_frame_dualfetch(&gGb);
}

size_t walnut_core_render_audio(const int16_t** samples) {
    static int16_t buffer[1024];
    minigb_apu_audio_callback(&gApu, buffer);
    if (samples != NULL) {
        *samples = buffer;
    }
    return AUDIO_SAMPLES;
}

bool walnut_core_save(void) {
    if (!gSaveAvailable || gCartRam == NULL || gSaveSize == 0) {
        return false;
    }
    if (!gSaveDirty) {
        return true;
    }
    char tmpPath[260];
    const int tmpWritten = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", gSavePath);
    if (tmpWritten <= 0 || (size_t)tmpWritten >= sizeof(tmpPath)) {
        return false;
    }
    FILE* file = fopen(tmpPath, "wb");
    if (file == NULL) {
        return false;
    }
    bool ok = fwrite(gCartRam, 1, gSaveSize, file) == gSaveSize;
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
    gSaveDirty = false;
    return true;
}

typedef struct {
    char magic[4];
    uint32_t version;
    uint32_t gb_size;
    uint32_t apu_size;
    uint32_t sram_size;
} GbStateHeader;

static void* allocStateBuffer(size_t bytes) {
    const struct MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 4 };
    void* ptr = memory_alloc_with_policy(bytes, &policy);
    if (ptr == NULL) {
        ptr = malloc(bytes);
    }
    return ptr;
}

bool walnut_core_save_state(const char* path) {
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
    GbStateHeader header = { { 'R', 'G', 'B', 'S' }, 1,
                             (uint32_t)sizeof(struct gb_s), (uint32_t)sizeof(struct minigb_apu_ctx),
                             (uint32_t)gSaveSize };
    bool ok = fwrite(&header, sizeof(header), 1, file) == 1 &&
              fwrite(&gGb, sizeof(struct gb_s), 1, file) == 1 &&
              fwrite(&gApu, sizeof(struct minigb_apu_ctx), 1, file) == 1;
    if (ok && gSaveSize > 0 && gCartRam != NULL) {
        ok = fwrite(gCartRam, 1, gSaveSize, file) == gSaveSize;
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

bool walnut_core_load_state(const char* path) {
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    GbStateHeader header = {};
    bool ok = fread(&header, sizeof(header), 1, file) == 1 &&
              memcmp(header.magic, "RGBS", 4) == 0 && header.version == 1 &&
              header.gb_size == sizeof(struct gb_s) &&
              header.apu_size == sizeof(struct minigb_apu_ctx) &&
              header.sram_size == gSaveSize;
    if (ok) {
        const long current = ftell(file);
        if (current < 0 || fseek(file, 0, SEEK_END) != 0) {
            ok = false;
        } else {
            const long expected = (long)sizeof(header) + (long)header.gb_size + (long)header.apu_size +
                                  (long)header.sram_size;
            ok = ftell(file) == expected && fseek(file, (long)sizeof(header), SEEK_SET) == 0;
        }
    }
    if (!ok) {
        fclose(file);
        return false;
    }

    struct gb_s* loadedGb = (struct gb_s*)allocStateBuffer(sizeof(struct gb_s));
    struct minigb_apu_ctx* loadedApu = (struct minigb_apu_ctx*)allocStateBuffer(sizeof(struct minigb_apu_ctx));
    uint8_t* loadedRam = header.sram_size > 0 ? (uint8_t*)allocStateBuffer(header.sram_size) : NULL;
    if (loadedGb == NULL || loadedApu == NULL || (header.sram_size > 0 && loadedRam == NULL)) {
        free(loadedGb);
        free(loadedApu);
        free(loadedRam);
        fclose(file);
        return false;
    }
    ok = fread(loadedGb, sizeof(struct gb_s), 1, file) == 1 &&
         fread(loadedApu, sizeof(struct minigb_apu_ctx), 1, file) == 1 &&
         (header.sram_size == 0 || fread(loadedRam, 1, header.sram_size, file) == header.sram_size);
    fclose(file);
    if (!ok) {
        free(loadedGb);
        free(loadedApu);
        free(loadedRam);
        return false;
    }

    /* Restore runtime callback pointers that must not come from the snapshot. */
    loadedGb->gb_rom_read = gGb.gb_rom_read;
    loadedGb->gb_rom_read_16bit = gGb.gb_rom_read_16bit;
    loadedGb->gb_rom_read_32bit = gGb.gb_rom_read_32bit;
    loadedGb->gb_cart_ram_read = gGb.gb_cart_ram_read;
    loadedGb->gb_cart_ram_write = gGb.gb_cart_ram_write;
    loadedGb->gb_error = gGb.gb_error;
    loadedGb->gb_serial_tx = gGb.gb_serial_tx;
    loadedGb->gb_serial_rx = gGb.gb_serial_rx;
    loadedGb->gb_bootrom_read = gGb.gb_bootrom_read;
    loadedGb->display.lcd_draw_line = gGb.display.lcd_draw_line;
    loadedGb->direct.priv = gGb.direct.priv;
    gGb = *loadedGb;
    gApu = *loadedApu;
    if (header.sram_size > 0 && gCartRam != NULL) {
        memcpy(gCartRam, loadedRam, header.sram_size);
        gSaveDirty = true;
    }
    free(loadedGb);
    free(loadedApu);
    free(loadedRam);
    return true;
}

bool walnut_core_is_cgb(void) {
    return gGb.cgb.cgbMode != 0;
}

void walnut_core_shutdown(void) {
    walnut_core_save();
    if (gCartRam != NULL) {
        memory_free(gCartRam);
        gCartRam = NULL;
    }
    if (gRom != NULL) {
        memory_free(gRom);
        gRom = NULL;
    }
    gRomSize = 0;
    gSaveSize = 0;
    gFramebuffer = NULL;
}
