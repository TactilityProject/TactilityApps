// SPDX-License-Identifier: GPL-3.0-only
/* Game Boy Advance frontend for the RetroLab HAL (gpSP core, GPL-3.0-or-later integration). */
#include <retrolab/hal.h>
#include <retrolab/menu.h>

#include <app/scheduler.h>
#include <app/start.h>
#include <lvgl/module.h>
#include <tactility/log.h>
#include <tactility/memory.h>
#include <tactility/module.h>

extern "C" {
#include "gpsp_frame_stats.h"
#if defined(GPSP_BENCHMARK)
#include "gpsp_benchmark.h"
#endif
#include "gpsp_memory.h"
#include "gpsp_rv32_platform.h"
#include "gpsp_screen.h"
#include "libretro.h"
}

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <string>

#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
extern "C" {
extern const struct gpsp_rv32_platform_ops retrolab_gpsp_platform;
#include "riscv/rv32_code_arena.h"
#if defined(GPSP_BENCHMARK)
extern uint32_t gpsp_rv32_smc_cycles, gpsp_rv32_smc_calls; // rv32_block_runtime.cc
extern uint32_t gPublishCycles, gPublishCalls;             // gba_platform.c
#endif
}
#endif

namespace {

constexpr auto* TAG = "RetroLabGBA";
constexpr uint32_t GBA_WIDTH = 240;
constexpr uint32_t GBA_HEIGHT = 160;
constexpr int AUDIO_WARMUP_FRAMES = 30;
constexpr int STATS_INTERVAL_FRAMES = 300;
// How far the frame deadline may lag so that cheap (skipped) frames can make up for expensive
// ones. The HAL audio ring has room for this burst on top of its prefill.
constexpr uint64_t MAX_CATCH_UP_FRAMES = 3;
constexpr uint64_t JIT_UPKEEP_MIN_IDLE_US = 4000;

uint32_t gCurrentKeys = 0;
bool gFrameReady = false;
const uint16_t* gFrameData = nullptr;
size_t gFramePitch = 0;
int gAudioWarmup = 0;
int gGbaFrameskipInterval = 0;
bool gGbaVariableUpdate = false;
char gSystemDir[256] = {};
char gSaveDir[256] = {};
char gSramPath[256] = {};
uint32_t gSramHash = 0;
bool gLoaded = false;

int clampInt(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
// Claims JIT code chunks right after loading, while PSRAM is unfragmented. A chunk that can't be
// allocated later caps that cache for the whole session, and every flush of a small cache stalls
// the game while its code is translated again.
void reserveJitCache(gpsp_rv32_arena& arena, unsigned kib) {
    // Must stay available in one piece for the JIT's lookup table and for save states.
    constexpr size_t keepFree = 512 * 1024;
    const unsigned wanted = std::min(arena.max, kib * 1024 / GPSP_RV32_CHUNK_BYTES);
    while (arena.count > 0 && arena.count < wanted &&
           heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= keepFree + GPSP_RV32_CHUNK_BYTES + 4096 &&
           gpsp_rv32_arena_grow(&arena)) {
    }
}
#endif

#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
uint32_t readCycles() {
    uint32_t cycles;
    __asm__ volatile("rdcycle %0" : "=r"(cycles));
    return cycles;
}

// The app can't rely on its own sdkconfig here: early ESP32-P4 revisions run at 360 instead of 400 MHz.
uint32_t measureCyclesPerUs() {
    const uint64_t startUs = rg_hal_micros();
    const uint32_t start = readCycles();
    uint64_t now;
    do {
        now = rg_hal_micros();
    } while (now - startUs < 2000);
    return std::max<uint32_t>(1, (readCycles() - start) / static_cast<uint32_t>(now - startUs));
}
#endif

#if defined(GPSP_BENCHMARK)
// Sums the core's per-frame counters and logs averages per emulated frame.
class CoreProfile {
    gpsp_benchmark_frame frame {};
    gpsp_benchmark_engine before {};
    gpsp_benchmark_engine after {};
    // [0] frames without drawing, [1] frames with drawing
    uint64_t cycles[2][GPSP_BENCHMARK_TIMING_BUCKET_COUNT] {};
    uint64_t enters[GPSP_BENCHMARK_TIMING_BUCKET_COUNT] {};
    uint64_t executeUs[2] {};
    uint64_t dmaBytes = 0;
    uint64_t directCalls = 0;
    uint64_t psgCalls = 0;
    uint32_t frames[2] {};
#if defined(GPSP_BENCHMARK_VIDEO_DETAIL)
    uint64_t video[8] {};
    uint32_t modeLines[6] {};
    uint32_t windowLines = 0;
#endif

public:
    void reset() {
        std::memset(cycles, 0, sizeof(cycles));
        std::memset(enters, 0, sizeof(enters));
        std::memset(executeUs, 0, sizeof(executeUs));
        std::memset(frames, 0, sizeof(frames));
        dmaBytes = directCalls = psgCalls = 0;
#if defined(GPSP_BENCHMARK_VIDEO_DETAIL)
        std::memset(video, 0, sizeof(video));
        std::memset(modeLines, 0, sizeof(modeLines));
        windowLines = 0;
#endif
        gpsp_benchmark_get_engine(&before);
        gpsp_benchmark_jit_hot_sites unused;
        gpsp_benchmark_take_hot_sites(&unused);
    }

    void addFrame(bool drawn) {
        gpsp_benchmark_get_last_frame(&frame);
        frames[drawn]++;
        executeUs[drawn] += frame.execute_us;
        for (int i = 0; i < GPSP_BENCHMARK_TIMING_BUCKET_COUNT; i++) {
            cycles[drawn][i] += frame.cpu.cycles[i];
            enters[i] += frame.cpu.enters[i];
        }
        dmaBytes += frame.cpu.dma_bytes;
        directCalls += frame.cpu.direct_calls;
        psgCalls += frame.cpu.psg_calls;
#if defined(GPSP_BENCHMARK_VIDEO_DETAIL)
        const auto& detail = frame.video_detail;
        const uint64_t values[8] = { detail.oam_cycles, detail.layers_cycles, detail.draw_cycles, detail.text_bg_cycles,
                                     detail.affine_bg_cycles, detail.bitmap_bg_cycles, detail.obj_layer_cycles, detail.effects_cycles };
        for (int i = 0; i < 8; i++) {
            video[i] += values[i];
        }
        for (int i = 0; i < 6; i++) {
            modeLines[i] += detail.mode_lines[i];
        }
        windowLines += detail.window_lines;
#endif
    }

    void log(uint32_t cyclesPerUs) {
        const uint32_t total = std::max<uint32_t>(1, frames[0] + frames[1]);
        for (int drawn = 0; drawn < 2; drawn++) {
            if (frames[drawn] == 0) {
                continue;
            }
            const auto us = [&](int bucket) {
                return static_cast<unsigned>(cycles[drawn][bucket] / cyclesPerUs / frames[drawn]);
            };
            LOG_I(TAG, "profile %s x%u at %u MHz: total %u us/f = cpu %u, sched %u, timer %u, dma %u, sound %u, scanline %u, video setup %u",
                  drawn ? "drawn" : "skipped", static_cast<unsigned>(frames[drawn]), static_cast<unsigned>(cyclesPerUs),
                  static_cast<unsigned>(executeUs[drawn] / frames[drawn]), us(GPSP_BENCHMARK_CPU), us(GPSP_BENCHMARK_SCHED),
                  us(GPSP_BENCHMARK_TIMER), us(GPSP_BENCHMARK_DMA), us(GPSP_BENCHMARK_SOUND), us(GPSP_BENCHMARK_SCANLINE),
                  us(GPSP_BENCHMARK_VIDEO_SETUP));
        }
        LOG_I(TAG, "profile calls/f: sched %u, dma %u (%u bytes), sound fifo %u, psg %u",
              static_cast<unsigned>(enters[GPSP_BENCHMARK_SCHED] / total), static_cast<unsigned>(enters[GPSP_BENCHMARK_DMA] / total),
              static_cast<unsigned>(dmaBytes / total), static_cast<unsigned>(directCalls / total), static_cast<unsigned>(psgCalls / total));
        gpsp_benchmark_get_engine(&after);
        const auto perFrame = [&](uint64_t gpsp_benchmark_engine::*field) {
            return static_cast<unsigned>((after.*field - before.*field) / total);
        };
        LOG_I(TAG, "profile jit us/f: lookup %u, blocks %u, interpreter %u; per frame: %u blocks, %u interpreted steps in %u runs; flushes rom %u ram %u",
              perFrame(&gpsp_benchmark_engine::lookup_cycles) / static_cast<unsigned>(cyclesPerUs),
              perFrame(&gpsp_benchmark_engine::block_cycles) / static_cast<unsigned>(cyclesPerUs),
              perFrame(&gpsp_benchmark_engine::scalar_cycles) / static_cast<unsigned>(cyclesPerUs),
              perFrame(&gpsp_benchmark_engine::blocks), perFrame(&gpsp_benchmark_engine::scalar_steps),
              perFrame(&gpsp_benchmark_engine::scalar_runs),
              static_cast<unsigned>(after.cache_flushes - before.cache_flushes),
              static_cast<unsigned>(after.ram_flushes - before.ram_flushes));
        LOG_I(TAG, "profile code writes/f: %u in %u us; code published %u times in %u us",
              static_cast<unsigned>(gpsp_rv32_smc_calls / total), static_cast<unsigned>(gpsp_rv32_smc_cycles / cyclesPerUs / total),
              static_cast<unsigned>(gPublishCalls / total), static_cast<unsigned>(gPublishCycles / cyclesPerUs / total));
        gpsp_rv32_smc_calls = gpsp_rv32_smc_cycles = gPublishCalls = gPublishCycles = 0;
        for (int i = 0; i < 4; i++) {
            LOG_I(TAG, "profile fallback #%d: thumb %02x %u, arm %02x %u (since start)", i + 1,
                  after.fallback_thumb_top[i].opcode_high_byte, static_cast<unsigned>(after.fallback_thumb_top[i].steps),
                  after.fallback_arm_top[i].opcode_high_byte, static_cast<unsigned>(after.fallback_arm_top[i].steps));
        }
#if defined(GPSP_BENCHMARK_JIT_DETAIL)
        const auto& a = after.jit_detail;
        const auto& b = before.jit_detail;
        const auto detail = [&](uint64_t gpsp_benchmark_jit_detail::*field) {
            return static_cast<unsigned>((a.*field - b.*field) / total);
        };
        const auto region = [&](uint64_t gpsp_benchmark_jit_region::*field) {
            return static_cast<unsigned>((a.block_cycles.*field - b.block_cycles.*field) / cyclesPerUs / total);
        };
        LOG_I(TAG, "profile code us/f: bios %u, ewram %u, iwram %u, rom %u; generated %u, helpers %u (%u calls)",
              region(&gpsp_benchmark_jit_region::bios), region(&gpsp_benchmark_jit_region::ewram),
              region(&gpsp_benchmark_jit_region::iwram), region(&gpsp_benchmark_jit_region::rom),
              detail(&gpsp_benchmark_jit_detail::code_cycles) / static_cast<unsigned>(cyclesPerUs),
              detail(&gpsp_benchmark_jit_detail::helper_cycles) / static_cast<unsigned>(cyclesPerUs),
              detail(&gpsp_benchmark_jit_detail::helper_calls));
        LOG_I(TAG, "profile memory/f: load fast %u slow %u, store fast %u slow %u, multi fast %u slow %u, arm %u (%u us) block %u (%u us), io %u, video %u",
              detail(&gpsp_benchmark_jit_detail::ram_load_fast), detail(&gpsp_benchmark_jit_detail::ram_load_slow),
              detail(&gpsp_benchmark_jit_detail::ram_store_fast), detail(&gpsp_benchmark_jit_detail::ram_store_slow),
              detail(&gpsp_benchmark_jit_detail::multi_fast), detail(&gpsp_benchmark_jit_detail::multi_slow),
              detail(&gpsp_benchmark_jit_detail::arm_memory_calls),
              detail(&gpsp_benchmark_jit_detail::arm_memory_cycles) / static_cast<unsigned>(cyclesPerUs),
              detail(&gpsp_benchmark_jit_detail::arm_block_calls),
              detail(&gpsp_benchmark_jit_detail::arm_block_cycles) / static_cast<unsigned>(cyclesPerUs),
              detail(&gpsp_benchmark_jit_detail::arm_memory_io), detail(&gpsp_benchmark_jit_detail::arm_memory_video));
        LOG_I(TAG, "profile exits/f: ready %u, budget %u, halt %u, irq %u, smc %u, resumed %u of %u",
              detail(&gpsp_benchmark_jit_detail::block_ready_exits), detail(&gpsp_benchmark_jit_detail::block_budget_exits),
              detail(&gpsp_benchmark_jit_detail::block_halt_exits), detail(&gpsp_benchmark_jit_detail::block_irq_alerts),
              detail(&gpsp_benchmark_jit_detail::block_smc_alerts), detail(&gpsp_benchmark_jit_detail::resume_successes),
              detail(&gpsp_benchmark_jit_detail::resume_attempts));
        gpsp_benchmark_jit_hot_sites hot;
        gpsp_benchmark_take_hot_sites(&hot);
        for (const auto& site : hot.top) {
            LOG_I(TAG, "profile hot %08x: %u of %u samples, %u us/f", static_cast<unsigned>(site.pc),
                  static_cast<unsigned>(site.samples), static_cast<unsigned>(hot.samples),
                  static_cast<unsigned>(site.cycles / cyclesPerUs / total));
        }
#endif
#if defined(GPSP_BENCHMARK_VIDEO_DETAIL)
        const uint32_t drawnFrames = std::max<uint32_t>(1, frames[1]);
        const auto videoUs = [&](int i) { return static_cast<unsigned>(video[i] / cyclesPerUs / drawnFrames); };
        LOG_I(TAG, "profile video us/drawn: oam %u, layers %u, draw %u (text %u, affine %u, bitmap %u, obj %u, effects %u)",
              videoUs(0), videoUs(1), videoUs(2), videoUs(3), videoUs(4), videoUs(5), videoUs(6), videoUs(7));
        LOG_I(TAG, "profile lines/f: mode0 %u, mode1 %u, mode2 %u, mode3 %u, mode4 %u, mode5 %u, windowed %u",
              static_cast<unsigned>(modeLines[0] / total), static_cast<unsigned>(modeLines[1] / total),
              static_cast<unsigned>(modeLines[2] / total), static_cast<unsigned>(modeLines[3] / total),
              static_cast<unsigned>(modeLines[4] / total), static_cast<unsigned>(modeLines[5] / total),
              static_cast<unsigned>(windowLines / total));
#endif
        reset();
    }
};

CoreProfile gProfile;
#endif

uint32_t hashBytes(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

void* allocTransient(size_t size) {
#ifdef ESP_PLATFORM
    void* ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return ptr != nullptr ? ptr : malloc(size);
#else
    return malloc(size);
#endif
}

void freeTransient(void* ptr) {
#ifdef ESP_PLATFORM
    heap_caps_free(ptr);
#else
    free(ptr);
#endif
}

bool writeWholeFile(const std::string& path, const void* data, size_t size) {
    const std::string tmpPath = path + ".tmp";
    FILE* file = std::fopen(tmpPath.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    const size_t written = std::fwrite(data, 1, size, file);
    const int closed = std::fclose(file);
    if (written != size || closed != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
    if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
        // FAT can't rename over an existing file
        std::remove(path.c_str());
        if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
            std::remove(tmpPath.c_str());
            return false;
        }
    }
    return true;
}

bool readWholeFile(const std::string& path, void* data, size_t capacity, size_t* outSize) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    const size_t read = std::fread(data, 1, capacity, file);
    const bool extra = std::fgetc(file) != EOF;
    std::fclose(file);
    if (extra) {
        return false;
    }
    if (outSize != nullptr) {
        *outSize = read;
    }
    return true;
}

bool makeStem(const char* romPath, char* stem, size_t stemSize) {
    const char* base = romPath;
    for (const char* p = romPath; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    // Only the extension is dropped: names can contain dots, e.g. "Super Mario Bros. 3 (USA).nes"
    const char* extension = std::strrchr(base, '.');
    const size_t baseLen = extension != nullptr ? static_cast<size_t>(extension - base) : std::strlen(base);
    size_t len = 0;
    while (len < baseLen && len + 1 < stemSize) {
        stem[len] = base[len];
        len++;
    }
    stem[len] = '\0';
    if (len == 0) {
        std::snprintf(stem, stemSize, "game");
    }
    return true;
}

bool makeStatePath(const char* relativeSavePath, int slot, char* out, size_t outSize) {
    const size_t len = std::strlen(relativeSavePath);
    if (len <= 4 || std::strcmp(relativeSavePath + len - 4, ".srm") != 0) {
        return false;
    }
    const int written = slot == 0
        ? std::snprintf(out, outSize, "%.*s.state", static_cast<int>(len - 4), relativeSavePath)
        : std::snprintf(out, outSize, "%.*s.slot%d.state", static_cast<int>(len - 4), relativeSavePath, slot + 1);
    return written > 0 && static_cast<size_t>(written) < outSize;
}

bool fileExists(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    std::fclose(file);
    return true;
}

bool saveSram() {
    if (!gLoaded || gSramPath[0] == '\0') {
        return true;
    }
    void* data = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    const size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (data == nullptr || size == 0) {
        return true;
    }
    const uint32_t hash = hashBytes(data, size);
    if (hash == gSramHash) {
        return true;
    }
    if (!writeWholeFile(gSramPath, data, size)) {
        LOG_W(TAG, "Unable to write SRAM %s", gSramPath);
        return false;
    }
    gSramHash = hash;
    return true;
}

bool loadSram() {
    if (!gLoaded || gSramPath[0] == '\0' || !fileExists(gSramPath)) {
        return false;
    }
    void* data = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    const size_t capacity = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (data == nullptr || capacity == 0) {
        return false;
    }
    char* temp = static_cast<char*>(allocTransient(capacity));
    if (temp == nullptr) {
        return false;
    }
    size_t size = 0;
    const bool ok = readWholeFile(gSramPath, temp, capacity, &size);
    if (ok) {
        std::memcpy(data, temp, size);
        gSramHash = hashBytes(data, capacity);
    }
    freeTransient(temp);
    return ok;
}

bool saveStateFile(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    const size_t size = retro_serialize_size();
    if (size == 0) {
        return false;
    }
    void* state = allocTransient(size);
    if (state == nullptr) {
        return false;
    }
    const bool ok = retro_serialize(state, size) && writeWholeFile(path, state, size);
    freeTransient(state);
    saveSram();
    return ok;
}

bool loadStateFile(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    const size_t expected = retro_serialize_size();
    if (expected == 0) {
        return false;
    }
    char* state = static_cast<char*>(allocTransient(expected));
    if (state == nullptr) {
        return false;
    }
    size_t size = 0;
    const bool read = readWholeFile(path, state, expected, &size);
    const bool ok = read && size == expected && retro_unserialize(state, size);
    freeTransient(state);
    if (ok) {
        gSramHash = 0;
        saveSram();
    }
    return ok;
}

void coreLog(enum retro_log_level level, const char* format, ...) {
    char message[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    const int halLevel = level == RETRO_LOG_ERROR ? RG_LOG_ERROR
        : (level == RETRO_LOG_WARN ? RG_LOG_WARN : (level == RETRO_LOG_DEBUG ? RG_LOG_DEBUG : RG_LOG_INFO));
    rg_hal_log(halLevel, "gpSP: %s", message);
}

bool environment(unsigned cmd, void* data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
            if (gSystemDir[0] == '\0') {
                return false;
            }
            *static_cast<const char**>(data) = gSystemDir;
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            if (gSaveDir[0] == '\0') {
                return false;
            }
            *static_cast<const char**>(data) = gSaveDir;
            return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
            return *static_cast<const enum retro_pixel_format*>(data) == RETRO_PIXEL_FORMAT_RGB565;
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<struct retro_log_callback*>(data)->log = coreLog;
            return true;
        case RETRO_ENVIRONMENT_GET_PERF_INTERFACE:
        {
            auto* perf = static_cast<struct retro_perf_callback*>(data);
            perf->get_time_usec = []() -> retro_time_t { return static_cast<retro_time_t>(rg_hal_micros()); };
            perf->get_cpu_features = []() -> uint64_t { return 0; };
#if defined(GPSP_BENCHMARK)
            perf->get_perf_counter = []() -> retro_perf_tick_t { return readCycles(); };
#else
            perf->get_perf_counter = []() -> retro_perf_tick_t { return 0; };
#endif
            perf->perf_register = [](struct retro_perf_counter*) {};
            perf->perf_start = [](struct retro_perf_counter*) {};
            perf->perf_stop = [](struct retro_perf_counter*) {};
            perf->perf_log = []() {};
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        {
            const bool changed = gGbaVariableUpdate;
            gGbaVariableUpdate = false;
            *static_cast<bool*>(data) = changed;
            return true;
        }
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool*>(data) = true;
            return true;
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
        case RETRO_ENVIRONMENT_SET_VARIABLES:
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
            return true;
        case RETRO_ENVIRONMENT_SET_MESSAGE:
        {
            const auto* message = static_cast<const struct retro_message*>(data);
            if (message != nullptr && message->msg != nullptr) {
                LOG_I(TAG, "gpSP: %s", message->msg);
            }
            return true;
        }
        case RETRO_ENVIRONMENT_SET_MESSAGE_EXT:
        {
            const auto* message = static_cast<const struct retro_message_ext*>(data);
            if (message != nullptr && message->msg != nullptr) {
                LOG_I(TAG, "gpSP: %s", message->msg);
            }
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE:
        {
            struct retro_variable* variable = static_cast<struct retro_variable*>(data);
            variable->value = nullptr;
            if (std::strcmp(variable->key, "gpsp_sound_rate") == 0) variable->value = "32768";
            else if (std::strcmp(variable->key, "gpsp_bios") == 0) variable->value = "auto";
            else if (std::strcmp(variable->key, "gpsp_boot_mode") == 0) variable->value = "game";
            else if (std::strcmp(variable->key, "gpsp_serial") == 0) variable->value = "disabled";
            else if (std::strcmp(variable->key, "gpsp_rtc_time_source") == 0) variable->value = "system";
            else if (std::strcmp(variable->key, "gpsp_frameskip") == 0) variable->value = gGbaFrameskipInterval > 0 ? "fixed_interval" : "disabled";
            else if (std::strcmp(variable->key, "gpsp_frameskip_interval") == 0) variable->value = gGbaFrameskipInterval > 0 ? "1" : "0";
            return variable->value != nullptr;
        }
        default:
            return false;
    }
}

void videoCallback(const void* data, unsigned width, unsigned height, size_t pitch) {
    if (data == nullptr || data == RETRO_HW_FRAME_BUFFER_VALID ||
        width != GBA_WIDTH || height != GBA_HEIGHT) {
        gFrameReady = false;
        gFrameData = nullptr;
        return;
    }
    gFrameData = static_cast<const uint16_t*>(data);
    gFramePitch = pitch;
    gFrameReady = true;
}

size_t audioBatchCallback(const int16_t* data, size_t frames) {
    if (data != nullptr && frames > 0) {
        if (gAudioWarmup > 0) {
            gAudioWarmup--;
        } else {
            rg_hal_audio_submit(data, frames);
        }
    }
    return frames;
}

void audioSampleCallback(int16_t left, int16_t right) {
    if (gAudioWarmup > 0) {
        gAudioWarmup--;
        return;
    }
    const int16_t frame[2] = { left, right };
    rg_hal_audio_submit(frame, 1);
}

void inputPollCallback() {}

int16_t inputStateCallback(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (port != 0 || device != RETRO_DEVICE_JOYPAD || index != 0) {
        return 0;
    }
    uint32_t key = 0;
    switch (id) {
        case RETRO_DEVICE_ID_JOYPAD_B: key = RG_KEY_B; break;
        case RETRO_DEVICE_ID_JOYPAD_A: key = RG_KEY_A; break;
        case RETRO_DEVICE_ID_JOYPAD_SELECT: key = RG_KEY_SELECT; break;
        case RETRO_DEVICE_ID_JOYPAD_START: key = RG_KEY_START; break;
        case RETRO_DEVICE_ID_JOYPAD_UP: key = RG_KEY_UP; break;
        case RETRO_DEVICE_ID_JOYPAD_DOWN: key = RG_KEY_DOWN; break;
        case RETRO_DEVICE_ID_JOYPAD_LEFT: key = RG_KEY_LEFT; break;
        case RETRO_DEVICE_ID_JOYPAD_RIGHT: key = RG_KEY_RIGHT; break;
        case RETRO_DEVICE_ID_JOYPAD_L: key = RG_KEY_L; break;
        case RETRO_DEVICE_ID_JOYPAD_R: key = RG_KEY_R; break;
        default: return 0;
    }
    return (gCurrentKeys & key) != 0 ? 1 : 0;
}

int runSession(int argc, char* argv[]) {
    const char* romPath = argc >= 2 ? argv[1] : nullptr;
    if (romPath == nullptr || romPath[0] == '\0') {
        LOG_E(TAG, "No ROM path given");
        return 1;
    }

    const bool lvglWasStarted = module_is_started(&lvgl_module);
    if (lvglWasStarted) {
        module_stop(&lvgl_module);
    }

    rg_hal_config_t config = {};
    config.width = GBA_WIDTH;
    config.height = GBA_HEIGHT;
    config.audio_sample_rate = 32768;
    config.audio_channels = 2;
    config.shoulder_buttons = true;
#ifdef ESP_PLATFORM
    config.smooth = false;
#else
    config.smooth = true;
#endif

    int result = 1;
    bool returnToLauncher = false;
    bool halReady = false;
    bool coreInited = false;
    bool coreLoaded = false;
    uint16_t* corePixels = nullptr;
    std::string statePaths[RG_MENU_STATE_SLOTS];

    if (!rg_hal_init(&config)) {
        LOG_E(TAG, "HAL init failed");
    } else {
        halReady = true;
        rg_menu_load_settings();

        rg_hal_make_user_dir("saves/gba");
        rg_hal_make_user_dir("bios");
        char pathBuffer[256] = {};
        if (rg_hal_user_path("saves/gba", pathBuffer, sizeof(pathBuffer))) {
            std::snprintf(gSaveDir, sizeof(gSaveDir), "%s", pathBuffer);
        }
        if (rg_hal_user_path("bios", pathBuffer, sizeof(pathBuffer))) {
            std::snprintf(gSystemDir, sizeof(gSystemDir), "%s", pathBuffer);
        }

        char stem[96] = {};
        makeStem(romPath, stem, sizeof(stem));
        char relativeSavePath[128] = {};
        std::snprintf(relativeSavePath, sizeof(relativeSavePath), "saves/gba/%s.srm", stem);
        char fullSavePath[256] = {};
        if (rg_hal_user_path(relativeSavePath, fullSavePath, sizeof(fullSavePath))) {
            std::snprintf(gSramPath, sizeof(gSramPath), "%s", fullSavePath);
        }
        for (int slot = 0; slot < RG_MENU_STATE_SLOTS; slot++) {
            char relativeStatePath[144] = {};
            char fullStatePath[256] = {};
            if (makeStatePath(relativeSavePath, slot, relativeStatePath, sizeof(relativeStatePath)) &&
                rg_hal_user_path(relativeStatePath, fullStatePath, sizeof(fullStatePath))) {
                statePaths[slot] = fullStatePath;
            }
        }

        corePixels = static_cast<uint16_t*>(malloc(GPSP_SCREEN_BUFFER_BYTES));
        if (corePixels == nullptr) {
            LOG_E(TAG, "Unable to allocate GBA screen buffer");
        } else {
            std::memset(corePixels, 0, GPSP_SCREEN_BUFFER_BYTES);
            gpsp_screen_set_buffer(corePixels);

            unsigned romMib = 1;
#ifdef ESP_PLATFORM
            const size_t mib = 1024u * 1024u;
            const size_t freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
#if defined(CONFIG_IDF_TARGET_ESP32P4)
            // Leave room for the JIT caches and lookup table, core state, save states and the UI.
            // On a clean Tab5 boot this allows 14 MiB of ROM cache, so 16 MiB cartridges only
            // have a small portion of pages left to stream from SD.
            const unsigned reserve = 3;
            const unsigned maxRom = 24;
            romMib = freePsram > reserve * mib
                ? static_cast<unsigned>(std::min<size_t>(maxRom, (freePsram - reserve * mib) / mib))
                : 1;
#else
            const unsigned reserve = 3;
            const unsigned maxRom = 4;
            romMib = freePsram > reserve * mib
                ? static_cast<unsigned>(std::min<size_t>(maxRom, (freePsram - reserve * mib) / mib))
                : 1;
            if (freePsram < 4 * mib) {
                LOG_W(TAG, "Low PSRAM (%u KB free), GBA ROM cache limited to %u MiB",
                      static_cast<unsigned>(freePsram / 1024), romMib);
            }
#endif
            LOG_I(TAG, "PSRAM %u KB free, GBA ROM cache budget %u MiB",
                  static_cast<unsigned>(freePsram / 1024), romMib);
#else
            romMib = 8;
#endif
            if (romMib < 1) {
                romMib = 1;
            }
            if (!gpsp_set_rom_buffer_limit(romMib)) {
                LOG_E(TAG, "Invalid GBA ROM cache budget %u MiB", romMib);
            } else {
                gGbaFrameskipInterval = 0;
                gGbaVariableUpdate = false;
#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
                gpsp_rv32_set_platform(&retrolab_gpsp_platform);
#endif
                retro_set_environment(environment);
                retro_set_video_refresh(videoCallback);
                retro_set_audio_sample(audioSampleCallback);
                retro_set_audio_sample_batch(audioBatchCallback);
                retro_set_input_poll(inputPollCallback);
                retro_set_input_state(inputStateCallback);
                retro_init();
                coreInited = true;

                struct retro_game_info game = {};
                game.path = romPath;
                if (!retro_load_game(&game)) {
                    LOG_E(TAG, "Unable to load GBA ROM %s", romPath);
                } else {
                    coreLoaded = true;
                    gLoaded = true;
                    loadSram();
#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
                    reserveJitCache(gpsp_rv32_rom_arena, 1024);
                    reserveJitCache(gpsp_rv32_ram_arena, 512);
#endif
                    {
                        void* sram = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
                        const size_t sramSize = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
                        if (sram != nullptr && sramSize > 0) {
                            gSramHash = hashBytes(sram, sramSize);
                        }
                    }

                    struct retro_system_av_info av = {};
                    retro_get_system_av_info(&av);
                    const double fps = av.timing.fps > 0.0 ? av.timing.fps : 59.7275;
                    const uint64_t framePeriodUs = static_cast<uint64_t>(1000000.0 / fps + 0.5);
                    LOG_I(TAG, "Loaded %s (gpSP, %.4f fps, %u Hz, %ux%u, save %s)",
                          romPath, fps, static_cast<unsigned>(av.timing.sample_rate),
                          GBA_WIDTH, GBA_HEIGHT,
                          gSramPath[0] == '\0' ? "disabled" : gSramPath);

                    uint64_t nextFrameTime = rg_hal_micros();
                    uint64_t windowStart = nextFrameTime;
                    int framesInWindow = 0;
                    int presentedInWindow = 0;
                    uint64_t emuUsInWindow = 0;
                    uint64_t presentUsInWindow = 0;
                    uint64_t emuMaxUsInWindow = 0;
                    uint32_t jitBlocks = 0, jitCycles = 0, pageLoads = 0, pageReloads = 0, pageCycles = 0;
                    uint32_t unusedRemaps = 0;
                    gpsp_jit_translation_stats(&jitBlocks, &jitCycles);
                    gpsp_rom_page_stats(&pageLoads, &pageReloads, &unusedRemaps, &pageCycles);
#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
                    const uint32_t cyclesPerUs = measureCyclesPerUs();
#endif
#if defined(GPSP_BENCHMARK)
                    gProfile.reset();
#endif
                    int skipFrames = 0;
                    double emuAvgUs = 0.0;
                    int saveTick = 0;
                    bool menuKeyHeld = false;
                    const bool audioActive = rg_hal_audio_active();
                    const bool asyncPresent = rg_hal_present_is_async();
                    gAudioWarmup = AUDIO_WARMUP_FRAMES;

                    // Tempo tracking for the adaptive resampler: measure the actual wall-clock
                    // frame interval, and only scale playback down when the core is sustainedly
                    // below real time. Full-speed play always uses the exact nominal step.
                    uint64_t tempoLastFrameUs = 0;
                    double tempoIntervalAvgUs = static_cast<double>(framePeriodUs);
                    int tempoSlowFrames = 0;
                    int tempoFastFrames = 0;
                    bool tempoSlowActive = false;
                    double tempoAppliedScale = 1.0;
                    double tempoLoggedScale = 1.0;
                    uint64_t tempoLastLogUs = 0;
                    double renderedEmuAvgUs = static_cast<double>(framePeriodUs);
                    int slowRenderFrames = 0;
                    int fastRenderFrames = 0;
                    gGbaFrameskipInterval = 0;
                    gGbaVariableUpdate = false;
                    rg_hal_audio_set_rate_scale(1.0f);

                    while (!rg_hal_exit_requested()) {
                        const uint32_t keys = rg_hal_input();
                        const bool menuKey = (keys & RG_KEY_MENU) != 0;
                        if (menuKey && !menuKeyHeld) {
                            menuKeyHeld = true;
                            gCurrentKeys = 0;
                            saveSram();
                            uint32_t slotMask = 0;
                            for (int slot = 0; slot < RG_MENU_STATE_SLOTS; slot++) {
                                if (fileExists(statePaths[slot])) {
                                    slotMask |= 1u << slot;
                                }
                            }
                            rg_menu_set_state_slots(slotMask);
                            const rg_menu_result_t menuResult =
                                rg_menu_run(GBA_WIDTH, GBA_HEIGHT, "PAUSED", RG_MENU_FLAG_STATES);
                            if (menuResult == RG_MENU_QUIT) {
                                returnToLauncher = true;
                                break;
                            }
                            if (menuResult == RG_MENU_SAVE_STATE || menuResult == RG_MENU_LOAD_STATE) {
                                const int slot = clampInt(rg_menu_get_state_slot(), 0, RG_MENU_STATE_SLOTS - 1);
                                const std::string& statePath = statePaths[slot];
                                if (menuResult == RG_MENU_SAVE_STATE) {
                                    const bool saved = saveStateFile(statePath);
                                    LOG_I(TAG, "state save slot %d %s: %s", slot + 1,
                                          saved ? "ok" : "failed", statePath.c_str());
                                } else {
                                    const bool loaded = loadStateFile(statePath);
                                    LOG_I(TAG, "state load slot %d %s: %s", slot + 1,
                                          loaded ? "ok" : "failed", statePath.c_str());
                                }
                            }
                            gCurrentKeys = 0;
                            skipFrames = 0;
                            emuAvgUs = 0.0;
                            framesInWindow = 0;
                            presentedInWindow = 0;
                            emuUsInWindow = 0;
                            emuMaxUsInWindow = 0;
                            presentUsInWindow = 0;
#if defined(GPSP_BENCHMARK)
                            gProfile.reset();
#endif
                            windowStart = rg_hal_micros();
                            nextFrameTime = windowStart;
                            gAudioWarmup = AUDIO_WARMUP_FRAMES;
                            tempoLastFrameUs = 0;
                            tempoIntervalAvgUs = static_cast<double>(framePeriodUs);
                            tempoSlowFrames = 0;
                            tempoFastFrames = 0;
                            tempoSlowActive = false;
                            tempoAppliedScale = 1.0;
                            tempoLoggedScale = 1.0;
                            tempoLastLogUs = 0;
                            renderedEmuAvgUs = static_cast<double>(framePeriodUs);
                            slowRenderFrames = 0;
                            fastRenderFrames = 0;
                            if (gGbaFrameskipInterval != 0) {
                                gGbaFrameskipInterval = 0;
                                gGbaVariableUpdate = true;
                            }
                            rg_hal_audio_set_rate_scale(1.0f);
                            continue;
                        }
                        menuKeyHeld = menuKey;

                        const uint64_t tempoNowUs = rg_hal_micros();
                        if (tempoLastFrameUs != 0) {
                            const uint64_t dt = tempoNowUs - tempoLastFrameUs;
                            if (dt > 0 && dt < 100000) {
                                tempoIntervalAvgUs += (static_cast<double>(dt) - tempoIntervalAvgUs) * 0.02;
                            }
                        }
                        tempoLastFrameUs = tempoNowUs;
                        {
                            const double actualFps = 1000000.0 / tempoIntervalAvgUs;
                            const double rawScale = actualFps / fps;
                            if (!tempoSlowActive) {
                                if (rawScale < 0.95) {
                                    if (++tempoSlowFrames >= 45) {
                                        tempoSlowActive = true;
                                        tempoFastFrames = 0;
                                    }
                                } else {
                                    tempoSlowFrames = 0;
                                }
                            } else {
                                if (rawScale > 0.985) {
                                    if (++tempoFastFrames >= 120) {
                                        tempoSlowActive = false;
                                        tempoSlowFrames = 0;
                                    }
                                } else {
                                    tempoFastFrames = 0;
                                }
                            }
                            double targetScale = 1.0;
                            if (tempoSlowActive) {
                                targetScale = rawScale > 1.0 ? 1.0 : (rawScale < 0.5 ? 0.5 : rawScale);
                            }
                            // Smooth the applied scale so frame-time variation in a heavy game
                            // doesn't flutter the pitch.
                            tempoAppliedScale += (targetScale - tempoAppliedScale) * 0.02;
                            if (!tempoSlowActive && std::fabs(tempoAppliedScale - 1.0) < 0.005) {
                                tempoAppliedScale = 1.0;
                            }
                            rg_hal_audio_set_rate_scale(static_cast<float>(tempoAppliedScale));
                            if (std::fabs(tempoAppliedScale - tempoLoggedScale) >= 0.03 &&
                                tempoNowUs - tempoLastLogUs >= 2000000) {
                                LOG_I(TAG, "Audio tempo scale %.0f%% (%.1f fps)", tempoAppliedScale * 100.0, actualFps);
                                tempoLoggedScale = tempoAppliedScale;
                                tempoLastLogUs = tempoNowUs;
                            }
                        }

                        gCurrentKeys = keys & ~(RG_KEY_MENU | RG_KEY_OPTION);
                        const bool draw = skipFrames == 0;
                        uint16_t* framebuffer = draw ? rg_hal_acquire_frame() : nullptr;
                        // On async presenters acquire_frame() hands us the real double-buffered
                        // output slot. Let gpSP render straight into it instead of rendering into
                        // a private buffer and copying 75 KiB every frame. On skipped frames and
                        // fallback presenters, render into the private buffer instead.
                        const bool directRender = draw && asyncPresent && framebuffer != nullptr &&
                            framebuffer != rg_hal_framebuffer();
                        gpsp_screen_set_buffer(directRender ? framebuffer : corePixels);
                        const uint64_t frameStart = rg_hal_micros();
                        gFrameReady = false;
                        gFrameData = nullptr;
                        retro_run();
                        const uint64_t afterEmu = rg_hal_micros();
                        const bool frameProduced = gFrameReady && gFrameData != nullptr;
#if defined(GPSP_BENCHMARK)
                        gProfile.addFrame(frameProduced);
#endif
                        // Frame skipping is done inside gpSP (which then skips PPU rendering), so
                        // the OFF and HALF settings map directly onto its fixed interval.
                        const uint8_t skipMode = rg_hal_get_frame_skip_mode();
                        if (skipMode == 1 || skipMode == 2) {
                            const int forcedInterval = skipMode == 2 ? 1 : 0;
                            if (gGbaFrameskipInterval != forcedInterval) {
                                gGbaFrameskipInterval = forcedInterval;
                                gGbaVariableUpdate = true;
                            }
                            slowRenderFrames = 0;
                            fastRenderFrames = 0;
                        } else if (frameProduced) {
                            // Frameskip decision based on the cost of frames that actually
                            // rendered (skipped frames have no PPU render cost). When a heavy
                            // scene consistently exceeds the frame budget, gpSP skips PPU
                            // rendering on alternate frames so CPU/audio can still run at full
                            // speed; when the scene becomes light again, full-rate rendering
                            // resumes.
                            const double emuCost = static_cast<double>(afterEmu - frameStart);
                            renderedEmuAvgUs += (emuCost - renderedEmuAvgUs) * 0.08;
                            if (gGbaFrameskipInterval == 0) {
                                if (renderedEmuAvgUs > static_cast<double>(framePeriodUs) * 0.95) {
                                    if (++slowRenderFrames >= 10) {
                                        slowRenderFrames = 0;
                                        fastRenderFrames = 0;
                                        gGbaFrameskipInterval = 1;
                                        gGbaVariableUpdate = true;
                                        LOG_I(TAG, "Enabling frameskip (render emu %.0f us/f)", renderedEmuAvgUs);
                                    }
                                } else {
                                    slowRenderFrames = 0;
                                }
                            } else {
                                if (renderedEmuAvgUs < static_cast<double>(framePeriodUs) * 0.85) {
                                    if (++fastRenderFrames >= 60) {
                                        fastRenderFrames = 0;
                                        slowRenderFrames = 0;
                                        gGbaFrameskipInterval = 0;
                                        gGbaVariableUpdate = true;
                                        LOG_I(TAG, "Disabling frameskip (render emu %.0f us/f)", renderedEmuAvgUs);
                                    }
                                } else {
                                    fastRenderFrames = 0;
                                }
                            }
                        }
                        if (draw) {
                            if (framebuffer != nullptr && frameProduced) {
                                if (gFrameData != framebuffer) {
                                    const size_t rowBytes = GBA_WIDTH * sizeof(uint16_t);
                                    if (gFramePitch == rowBytes) {
                                        std::memcpy(framebuffer, gFrameData, rowBytes * GBA_HEIGHT);
                                    } else {
                                        for (uint32_t y = 0; y < GBA_HEIGHT; y++) {
                                            std::memcpy(framebuffer + y * GBA_WIDTH,
                                                        reinterpret_cast<const uint8_t*>(gFrameData) + y * gFramePitch,
                                                        rowBytes);
                                        }
                                    }
                                }
                                rg_hal_present();
                                presentedInWindow++;
                            } else if (framebuffer != nullptr) {
                                // Core skipped rendering this frame (frameskip); release the
                                // acquired output slot without presenting stale pixels.
                                rg_hal_discard_frame();
                            }
                        }
                        const uint64_t frameEnd = rg_hal_micros();
                        if ((++saveTick % 600) == 0) {
                            saveSram();
                        }

                        emuUsInWindow += afterEmu - frameStart;
                        emuMaxUsInWindow = std::max(emuMaxUsInWindow, afterEmu - frameStart);
                        presentUsInWindow += frameEnd - afterEmu;
                        framesInWindow++;
                        if (framesInWindow >= STATS_INTERVAL_FRAMES) {
                            const uint64_t windowUs = frameEnd - windowStart;
                            const double emuFps = windowUs > 0 ? framesInWindow * 1000000.0 / static_cast<double>(windowUs) : 0.0;
                            const double renderFps = windowUs > 0 ? presentedInWindow * 1000000.0 / static_cast<double>(windowUs) : 0.0;
                            LOG_I(TAG, "stats: %d emu frames (%.1f fps), %d rendered (%.1f fps), emu %llu us/f, present %llu us/rendered, audio %s, heap free %u KB, ext free %u KB",
                                  framesInWindow, emuFps, presentedInWindow, renderFps,
                                  static_cast<unsigned long long>(emuUsInWindow / framesInWindow),
                                  static_cast<unsigned long long>(presentedInWindow > 0 ? presentUsInWindow / presentedInWindow : 0),
                                  audioActive ? "on" : "off",
                                  static_cast<unsigned>(memory_heap_free() / 1024),
                                  static_cast<unsigned>(memory_external_free() / 1024));
#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
                            // Shows whether slow frames come from translating code or reading the ROM from SD.
                            {
                                uint32_t blocks, cycles, loads, reloads, remaps, loadCycles;
                                gpsp_jit_translation_stats(&blocks, &cycles);
                                gpsp_rom_page_stats(&loads, &reloads, &remaps, &loadCycles);
                                const uint32_t cyclesPerMs = cyclesPerUs * 1000u;
                                LOG_I(TAG, "core stats: slowest frame %u us, JIT %u blocks %u ms, SD pages %u (%u reloads) %u ms, largest free %u KB",
                                      static_cast<unsigned>(emuMaxUsInWindow),
                                      static_cast<unsigned>(blocks - jitBlocks),
                                      static_cast<unsigned>((cycles - jitCycles) / cyclesPerMs),
                                      static_cast<unsigned>(loads - pageLoads),
                                      static_cast<unsigned>(reloads - pageReloads),
                                      static_cast<unsigned>((loadCycles - pageCycles) / cyclesPerMs),
                                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
                                jitBlocks = blocks;
                                jitCycles = cycles;
                                pageLoads = loads;
                                pageReloads = reloads;
                                pageCycles = loadCycles;
                            }
#endif
#if defined(GPSP_BENCHMARK)
                            gProfile.log(cyclesPerUs);
#endif
                            emuMaxUsInWindow = 0;
                            framesInWindow = 0;
                            presentedInWindow = 0;
                            emuUsInWindow = 0;
                            presentUsInWindow = 0;
                            windowStart = rg_hal_micros();
                        }

                        const uint64_t emuCost = afterEmu - frameStart;
                        emuAvgUs += (static_cast<double>(emuCost) - emuAvgUs) * 0.125;
                        if (skipMode == 1 || skipMode == 2 || asyncPresent || gGbaFrameskipInterval != 0) {
                            // Never combine presenter skipping with gpSP's own skipping: both
                            // alternate, so they could lock in step and never show a frame.
                            skipFrames = 0;
                        } else if (draw) {
                            const uint64_t presentCost = frameEnd - afterEmu;
                            int skips = 0;
                            if (emuAvgUs < static_cast<double>(framePeriodUs)) {
                                const double available = static_cast<double>(framePeriodUs) - emuAvgUs;
                                skips = static_cast<int>(std::ceil(static_cast<double>(presentCost) / available)) - 1;
                            } else {
                                skips = 1;
                            }
                            if (skips < 0) skips = 0;
                            if (skips > 5) skips = 5;
                            skipFrames = skips;
                        } else if (skipFrames > 0) {
                            skipFrames--;
                        }

                        nextFrameTime += framePeriodUs;
                        uint64_t now = rg_hal_micros();
                        if (now + JIT_UPKEEP_MIN_IDLE_US < nextFrameTime) {
                            // Grows the JIT's lookup table in idle time instead of in the middle of a frame.
                            gpsp_jit_upkeep();
                            now = rg_hal_micros();
                        }
                        if (now < nextFrameTime) {
                            const uint64_t remaining = nextFrameTime - now;
                            if (remaining > 1200) {
                                rg_hal_delay_us(static_cast<uint32_t>(remaining - 300));
                            }
                        } else if (now - nextFrameTime > framePeriodUs * MAX_CATCH_UP_FRAMES) {
                            // Behind schedule: keep a small, bounded debt so later cheap frames
                            // can catch up, without bursting enough audio to overflow the ring.
                            nextFrameTime = now - framePeriodUs * MAX_CATCH_UP_FRAMES;
                        }
                    }

                    saveSram();
                    result = 0;
                }
            }
        }
    }

    if (coreInited) {
        // gpSP frees its current screen buffer in retro_deinit(), so point it back at the
        // frontend-owned buffer (never at a HAL output slot).
        if (corePixels != nullptr) {
            gpsp_screen_set_buffer(corePixels);
        }
        if (coreLoaded) {
            retro_unload_game();
        }
        retro_deinit();
        coreInited = false;
        coreLoaded = false;
        corePixels = nullptr; /* freed by retro_deinit */
    } else if (corePixels != nullptr) {
        free(corePixels);
    }
    gLoaded = false;
    if (halReady) {
        rg_hal_shutdown();
    }
    if (returnToLauncher) {
        AppStartContext context = {};
        if (app_start_context_from_id("tactility.retrolab.launcher", &context) == ERROR_NONE) {
            // Keeps autostart.txt from launching the same ROM again
            const char* arguments[] = { "tactility.retrolab.launcher", "--no-autostart", nullptr };
            app_start_context_set_arguments(&context, arguments);
            AppInstanceId instance = 0;
            if (app_start_with_context(&context, &instance) == ERROR_NONE) {
                LOG_I(TAG, "Returning to Retro Lab launcher");
                return result;
            }
        }
        LOG_W(TAG, "Could not start Retro Lab launcher, returning to system UI");
    }
    if (!module_is_started(&lvgl_module)) {
        module_start(&lvgl_module);
    }
    return result;
}

} // namespace

extern "C" int main(int argc, char* argv[]) {
    return rg_hal_run_session(runSession, argc, argv);
}
