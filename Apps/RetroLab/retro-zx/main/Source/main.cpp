// SPDX-License-Identifier: GPL-3.0-only
/* ZX Spectrum 48K app for the shared Retro Lab HAL. */
#include <retrolab/hal.h>
#include <retrolab/menu.h>

#include <app/start.h>
#include <lvgl/module.h>
#include <tactility/log.h>
#include <tactility/module.h>

#include "zx_core.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

namespace {
constexpr auto* TAG = "RetroLabZX";
constexpr uint32_t AUDIO_RATE = 31250;
constexpr uint64_t FRAME_PERIOD_US = 19968;
constexpr uint16_t FRAME_WIDTH = 256;
constexpr uint16_t FRAME_HEIGHT = 192;
constexpr int STATS_FRAMES = 300;

int runSession(int argc, char* argv[]) {
    const char* sessionPath = argc >= 2 ? argv[1] : nullptr;
    if (sessionPath != nullptr && sessionPath[0] == '\0') sessionPath = nullptr;
    const std::string pathText = sessionPath != nullptr ? sessionPath : "";
    const size_t pathDot = pathText.find_last_of('.');
    const size_t pathSlash = pathText.find_last_of("/\\");
    std::string extension = pathDot == std::string::npos || (pathSlash != std::string::npos && pathDot < pathSlash)
        ? "" : pathText.substr(pathDot);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const bool snapshotMode = extension == ".z80" || extension == ".sna" || extension == ".tap" || extension == ".tzx";
    const bool basicMode = !snapshotMode;

    const bool lvglWasStarted = module_is_started(&lvgl_module);
    if (lvglWasStarted) module_stop(&lvgl_module);

    if (!zx_core_init(sessionPath)) {
        LOG_E(TAG, "Could not load %s; expected a valid 48K snapshot or a 16 KiB 48.rom",
              basicMode ? "ZX BASIC" : sessionPath);
        if (lvglWasStarted) module_start(&lvgl_module);
        return 1;
    }

    rg_hal_config_t config {};
    config.width = FRAME_WIDTH;
    config.height = FRAME_HEIGHT;
    config.audio_sample_rate = AUDIO_RATE;
    config.audio_channels = 2;
#ifdef ESP_PLATFORM
    config.smooth = false;
#else
    config.smooth = true;
#endif
    if (!rg_hal_init(&config)) {
        LOG_E(TAG, "HAL init failed");
        zx_core_shutdown();
        if (lvglWasStarted) module_start(&lvgl_module);
        return 1;
    }

    rg_menu_load_settings();
    LOG_I(TAG, "Loaded %s (ESPectrum/JLS Z80, Spectrum 48K, ROM=%s, 50.08 Hz, 256x192, audio %u Hz)",
          basicMode ? "ZX BASIC" : sessionPath, zx_core_rom_source(), static_cast<unsigned>(AUDIO_RATE));

    bool menuKeyHeld = false;
    bool returnToLauncher = false;
    bool trackballWasDown = false;
    bool trackballLongTriggered = false;
    uint8_t trackballEnterFrames = 0;
    uint64_t trackballDownAt = 0;
    uint64_t nextFrameTime = rg_hal_micros();
    uint64_t windowStart = nextFrameTime;
    uint64_t emulationTotalUs = 0;
    uint64_t emulationMaxUs = 0;
    uint32_t framesInWindow = 0;
    rg_hal_keyboard_key_t rawKeys[16] {};
    int16_t stereoAudio[640 * 2] {};

    while (!rg_hal_exit_requested()) {
        const uint32_t buttons = rg_hal_input();
        const size_t rawKeyCount = std::min(rg_hal_keyboard_keys(rawKeys, std::size(rawKeys)), std::size(rawKeys));
        const uint64_t inputNow = rg_hal_micros();
        const bool trackballDown = rg_hal_trackball_button_pressed();
        bool trackballLongPress = false;
        if (trackballDown && !trackballWasDown) {
            trackballDownAt = inputNow;
            trackballLongTriggered = false;
        } else if (trackballDown && !trackballLongTriggered && inputNow - trackballDownAt >= 1000000) {
            trackballLongTriggered = true;
            trackballLongPress = true;
        } else if (!trackballDown && trackballWasDown) {
            const bool reachedMenuHold = trackballLongTriggered || inputNow - trackballDownAt >= 1000000;
            if (reachedMenuHold && !trackballLongTriggered) {
                trackballLongPress = true;
                trackballLongTriggered = true;
            } else if (!reachedMenuHold) {
                trackballEnterFrames = 2;
            }
            trackballLongTriggered = false;
        }
        trackballWasDown = trackballDown;
        bool physicalQ = false;
        bool menuChord = false;
        bool menuAltEnter = false;
        for (size_t i = 0; i < rawKeyCount; i++) {
            const auto& key = rawKeys[i];
            const bool isQ = key.code == 'q' || key.code == 'Q';
            const bool isEnter = key.hid_keycode == 0x28 || key.code == '\n' || key.code == '\r';
            physicalQ |= isQ;
            menuChord |= isQ && (key.modifiers & (RG_HAL_KEYBOARD_MOD_CTRL | RG_HAL_KEYBOARD_MOD_ALT)) ==
                (RG_HAL_KEYBOARD_MOD_CTRL | RG_HAL_KEYBOARD_MOD_ALT);
            menuAltEnter |= isEnter && (key.modifiers & (RG_HAL_KEYBOARD_MOD_CTRL | RG_HAL_KEYBOARD_MOD_ALT | RG_HAL_KEYBOARD_MOD_SHIFT)) ==
                RG_HAL_KEYBOARD_MOD_ALT;
        }

        const bool menuKey = menuChord || menuAltEnter || trackballLongPress || ((buttons & RG_KEY_MENU) != 0 && !physicalQ);
        if (menuKey && !menuKeyHeld) {
            menuKeyHeld = true;
            const rg_menu_result_t menuResult = rg_menu_run(FRAME_WIDTH, FRAME_HEIGHT, "PAUSED", 0);
            if (menuResult == RG_MENU_QUIT) {
                returnToLauncher = true;
                break;
            }
            nextFrameTime = rg_hal_micros();
            continue;
        }
        menuKeyHeld = menuKey;
        // Keep menu shortcuts out of the Spectrum matrix until their keys are released.
        if (menuChord || menuAltEnter) {
            nextFrameTime = rg_hal_micros();
            continue;
        }

        zx_core_set_input(rg_hal_controller_input(), rawKeys, rawKeyCount);
        const bool trackballEnter = trackballEnterFrames > 0;
        if (trackballEnterFrames > 0) trackballEnterFrames--;
        zx_core_set_trackball_input(rg_hal_trackball_directions(), trackballEnter);
        uint16_t* framebuffer = rg_hal_acquire_frame();
        const uint64_t emulationStart = rg_hal_micros();
        zx_core_run_frame(framebuffer);
        const uint64_t emulationUs = rg_hal_micros() - emulationStart;
        rg_hal_present();

        size_t audioFrames = 0;
        const int16_t* audio = zx_core_audio(&audioFrames);
        if (audio != nullptr && audioFrames > 0) {
            const size_t count = std::min(audioFrames, sizeof(stereoAudio) / (sizeof(stereoAudio[0]) * 2));
            for (size_t i = 0; i < count; i++) {
                stereoAudio[i * 2] = audio[i];
                stereoAudio[i * 2 + 1] = audio[i];
            }
            rg_hal_audio_submit(stereoAudio, count);
        }

        emulationTotalUs += emulationUs;
        emulationMaxUs = std::max(emulationMaxUs, emulationUs);
        framesInWindow++;
        if (framesInWindow == STATS_FRAMES) {
            const uint64_t elapsed = rg_hal_micros() - windowStart;
            const uint32_t avgUs = static_cast<uint32_t>(emulationTotalUs / framesInWindow);
            const uint32_t fps10 = elapsed == 0 ? 0 : static_cast<uint32_t>((framesInWindow * 10000000ULL) / elapsed);
            LOG_I(TAG, "ZX timing: core_avg=%u us core_max=%u us target=%llu us fps=%u.%u",
                  avgUs, static_cast<uint32_t>(emulationMaxUs),
                  static_cast<unsigned long long>(FRAME_PERIOD_US), fps10 / 10, fps10 % 10);
            windowStart = rg_hal_micros();
            emulationTotalUs = 0;
            emulationMaxUs = 0;
            framesInWindow = 0;
        }

        nextFrameTime += FRAME_PERIOD_US;
        const uint64_t now = rg_hal_micros();
        if (now + 500 < nextFrameTime) {
            rg_hal_delay_us(static_cast<uint32_t>(nextFrameTime - now));
        } else if (now > nextFrameTime + FRAME_PERIOD_US * 2) {
            nextFrameTime = now;
        }
    }

    zx_core_shutdown();
    rg_hal_shutdown();
    if (returnToLauncher) {
        AppStartContext context {};
        if (app_start_context_from_id("tactility.retrolab.launcher", &context) == ERROR_NONE) {
            const char* arguments[] = { "tactility.retrolab.launcher", "--no-autostart", rg_hal_get_rotation_argument(), nullptr };
            app_start_context_set_arguments(&context, arguments);
            AppInstanceId instance = 0;
            if (app_start_with_context(&context, &instance) == ERROR_NONE) {
                LOG_I(TAG, "Returning to Retro Lab launcher");
                return 0;
            }
        }
        LOG_W(TAG, "Could not start Retro Lab launcher, returning to system UI");
    }
    if (lvglWasStarted) module_start(&lvgl_module);
    return 0;
}
}

extern "C" int app_main(int argc, char* argv[]) {
    return rg_hal_run_session(runSession, argc, argv);
}
