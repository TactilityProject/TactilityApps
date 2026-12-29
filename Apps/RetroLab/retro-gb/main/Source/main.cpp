// SPDX-License-Identifier: GPL-3.0-only
/* Game Boy / Game Boy Color frontend for the RetroLab HAL (Walnut-CGB core). */
#include <retrolab/hal.h>
#include <retrolab/menu.h>

#include <app/scheduler.h>
#include <app/start.h>
#include <lvgl/module.h>
#include <tactility/log.h>
#include <tactility/memory.h>
#include <tactility/module.h>

#include "walnut_core.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace {

constexpr auto* TAG = "RetroLabGB";
constexpr uint32_t SAMPLE_RATE = 22050;
constexpr int AUDIO_WARMUP_FRAMES = 60;
constexpr double FRAME_US = 70224.0 * 1000000.0 / 4194304.0; // DMG/CGB frame: 59.7275 Hz
constexpr int STATS_INTERVAL_FRAMES = 300;

int gAudioWarmupRemaining = AUDIO_WARMUP_FRAMES;

uint8_t mapInput(uint32_t keys) {
    uint8_t pad = 0;
    if (keys & RG_KEY_UP) pad |= WALNUT_PAD_UP;
    if (keys & RG_KEY_RIGHT) pad |= WALNUT_PAD_RIGHT;
    if (keys & RG_KEY_DOWN) pad |= WALNUT_PAD_DOWN;
    if (keys & RG_KEY_LEFT) pad |= WALNUT_PAD_LEFT;
    if (keys & RG_KEY_A) pad |= WALNUT_PAD_A;
    if (keys & RG_KEY_B) pad |= WALNUT_PAD_B;
    if (keys & RG_KEY_SELECT) pad |= WALNUT_PAD_SELECT;
    if (keys & RG_KEY_START) pad |= WALNUT_PAD_START;
    return pad;
}

bool makeSavePath(const char* romPath, char* out, size_t outSize) {
    const char* base = romPath;
    for (const char* p = romPath; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    char stem[96] = {};
    // Only the extension is dropped: names can contain dots, e.g. "Super Mario Bros. 3 (USA).nes"
    const char* extension = std::strrchr(base, '.');
    const size_t baseLen = extension != nullptr ? static_cast<size_t>(extension - base) : std::strlen(base);
    size_t len = 0;
    while (len < baseLen && len + 1 < sizeof(stem)) {
        stem[len] = base[len];
        len++;
    }
    stem[len] = '\0';
    if (len == 0) {
        std::snprintf(stem, sizeof(stem), "game");
    }
    const int written = std::snprintf(out, outSize, "saves/gb/%s.srm", stem);
    return written > 0 && static_cast<size_t>(written) < outSize;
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

    rg_hal_config_t config {};
    config.width = 160;
    config.height = 144;
    config.audio_sample_rate = SAMPLE_RATE;
    config.audio_channels = 2;
#ifdef ESP_PLATFORM
    config.smooth = false;
#else
    config.smooth = true;
#endif

    int result = 1;
    bool returnToLauncher = false;
    char relativeSavePath[96] = {};
    std::string savePath;
    bool saveAvailable = false;
    std::string statePaths[RG_MENU_STATE_SLOTS];

    if (!rg_hal_init(&config)) {
        LOG_E(TAG, "HAL init failed");
    } else {
        rg_menu_load_settings();
        if (makeSavePath(romPath, relativeSavePath, sizeof(relativeSavePath))) {
            rg_hal_make_user_dir("saves/gb");
            char fullSavePath[256] = {};
            if (rg_hal_user_path(relativeSavePath, fullSavePath, sizeof(fullSavePath))) {
                savePath = fullSavePath;
                saveAvailable = true;
            }
            for (int slot = 0; slot < RG_MENU_STATE_SLOTS; slot++) {
                char relativeStatePath[112] = {};
                char fullStatePath[256] = {};
                if (makeStatePath(relativeSavePath, slot, relativeStatePath, sizeof(relativeStatePath)) &&
                    rg_hal_user_path(relativeStatePath, fullStatePath, sizeof(fullStatePath))) {
                    statePaths[slot] = fullStatePath;
                }
            }
        }
        int coreError = -1;
        if (!walnut_core_init(romPath, saveAvailable ? savePath.c_str() : nullptr, rg_hal_framebuffer(), &coreError)) {
            LOG_E(TAG, "Walnut-CGB init failed (error %d)", coreError);
        } else {
            const std::time_t nowTime = std::time(nullptr);
            const std::tm* local = std::localtime(&nowTime);
            if (local != nullptr) {
                walnut_core_set_rtc(local->tm_yday, local->tm_hour, local->tm_min, local->tm_sec);
            }

            walnut_core_set_dmg_palette(rg_menu_get_gb_palette());
            LOG_I(TAG, "Loaded %s (walnut-cgb, %s, save %s)", romPath,
                  walnut_core_is_cgb() ? "CGB" : "DMG",
                  saveAvailable ? savePath.c_str() : "disabled");

            int lastPad = -1;
            int framesInWindow = 0;
            int presentedInWindow = 0;
            uint64_t emuUsInWindow = 0;
            uint64_t presentUsInWindow = 0;
            uint64_t windowStart = rg_hal_micros();
            const bool audioActive = rg_hal_audio_active();
            const uint64_t framePeriodUs = static_cast<uint64_t>(FRAME_US + 0.5);
            uint64_t nextFrameTime = rg_hal_micros();
            int skipFrames = 0;
            double emuAvgUs = 0.0;
            gAudioWarmupRemaining = AUDIO_WARMUP_FRAMES;
            bool menuKeyHeld = false;
            int saveTick = 0;

            while (!rg_hal_exit_requested()) {
                uint32_t keys = rg_hal_input();
                const bool menuKey = (keys & RG_KEY_MENU) != 0;
                if (menuKey && !menuKeyHeld) {
                    menuKeyHeld = true;
                    walnut_core_save();
                    uint32_t slotMask = 0;
                    for (int slot = 0; slot < RG_MENU_STATE_SLOTS; slot++) {
                        if (fileExists(statePaths[slot])) {
                            slotMask |= 1u << slot;
                        }
                    }
                    rg_menu_set_state_slots(slotMask);
                    const uint32_t menuFlags = (walnut_core_is_cgb()
                        ? 0u
                        : static_cast<uint32_t>(RG_MENU_FLAG_GB_PALETTE)) |
                        static_cast<uint32_t>(RG_MENU_FLAG_STATES);
                    const rg_menu_result_t menuResult = rg_menu_run(160, 144, "PAUSED", menuFlags);
                    if (menuResult == RG_MENU_QUIT) {
                        returnToLauncher = true;
                        break;
                    }
                    if (menuResult == RG_MENU_SAVE_STATE || menuResult == RG_MENU_LOAD_STATE) {
                        const int slot = std::clamp(rg_menu_get_state_slot(), 0, RG_MENU_STATE_SLOTS - 1);
                        const std::string& statePath = statePaths[slot];
                        if (menuResult == RG_MENU_SAVE_STATE) {
                            const bool saved = !statePath.empty() && walnut_core_save_state(statePath.c_str());
                            LOG_I(TAG, "state save slot %d %s: %s", slot + 1, saved ? "ok" : "failed", statePath.c_str());
                        } else {
                            const bool loaded = !statePath.empty() && walnut_core_load_state(statePath.c_str());
                            LOG_I(TAG, "state load slot %d %s: %s", slot + 1, loaded ? "ok" : "failed", statePath.c_str());
                        }
                    }
                    walnut_core_set_dmg_palette(rg_menu_get_gb_palette());
                    lastPad = -1;
                    skipFrames = 0;
                    emuAvgUs = 0.0;
                    framesInWindow = 0;
                    presentedInWindow = 0;
                    emuUsInWindow = 0;
                    presentUsInWindow = 0;
                    windowStart = rg_hal_micros();
                    nextFrameTime = windowStart;
                    continue;
                }
                menuKeyHeld = menuKey;

                const uint8_t pad = mapInput(keys);
                if (static_cast<int>(pad) != lastPad) {
                    walnut_core_set_pad(pad);
                    lastPad = static_cast<int>(pad);
                }

                const bool draw = skipFrames == 0;
                const uint64_t frameStart = rg_hal_micros();
                uint16_t* framebuffer = draw ? rg_hal_acquire_frame() : rg_hal_framebuffer();
                walnut_core_set_framebuffer(framebuffer);
                walnut_core_run_frame();
                const uint64_t afterEmu = rg_hal_micros();
                if (draw) {
                    rg_hal_present();
                    presentedInWindow++;
                }
                const int16_t* audioSamples = nullptr;
                const size_t audioFrames = walnut_core_render_audio(&audioSamples);
                if (audioSamples != nullptr && audioFrames > 0) {
                    if (gAudioWarmupRemaining > 0) {
                        gAudioWarmupRemaining--;
                    } else {
                        rg_hal_audio_submit(audioSamples, audioFrames);
                    }
                }
                const uint64_t frameEnd = rg_hal_micros();
                if ((++saveTick % 600) == 0) {
                    walnut_core_save();
                }

                emuUsInWindow += afterEmu - frameStart;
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
                    framesInWindow = 0;
                    presentedInWindow = 0;
                    emuUsInWindow = 0;
                    presentUsInWindow = 0;
                    windowStart = rg_hal_micros();
                }

                const uint64_t emuCost = afterEmu - frameStart;
                emuAvgUs += (static_cast<double>(emuCost) - emuAvgUs) * 0.125;
                const uint8_t skipMode = rg_hal_get_frame_skip_mode();
                if (skipMode == 1) {
                    skipFrames = 0;
                } else if (skipMode == 2) {
                    skipFrames = skipFrames == 0 ? 1 : skipFrames - 1;
                } else if (rg_hal_present_is_async()) {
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
                const uint64_t now = rg_hal_micros();
                if (now < nextFrameTime) {
                    const uint64_t remaining = nextFrameTime - now;
                    if (remaining > 1200) {
                        rg_hal_delay_us(static_cast<uint32_t>(remaining - 300));
                    }
                } else if (now - nextFrameTime > 1000000) {
                    nextFrameTime = now;
                }
            }

            walnut_core_shutdown();
            result = 0;
        }
    }

    rg_hal_shutdown();
    if (returnToLauncher) {
        AppStartContext context {};
        if (app_start_context_from_id("tactility.retrolab.launcher", &context) == ERROR_NONE) {
            // Keeps autostart.txt from launching the same ROM again
            const char* arguments[] = { "tactility.retrolab.launcher", "--no-autostart", rg_hal_get_rotation_argument(), nullptr };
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
