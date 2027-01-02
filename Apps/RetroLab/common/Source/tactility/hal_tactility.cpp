// SPDX-License-Identifier: GPL-3.0-only
/* Tactility backend for the Retro Lab HAL: shared session/init state and public C API. */
#include "hal_internal.h"

namespace retrolab_hal {

#ifdef ESP_PLATFORM
constexpr uint32_t SESSION_TASK_STACK = 12 * 1024;
// The session's priority is high, so lower priority tasks of its core (including the idle task,
// which feeds the watchdog) only run while it sleeps.
constexpr uint64_t MAX_US_WITHOUT_SLEEP = 500000;
uint64_t gLastSleepUs = 0;

struct SessionTaskArgs {
    int (*entry)(int, char**);
    int argc;
    char** argv;
    SemaphoreHandle_t done;
    int result;
};

void sessionTaskMain(void* parameter) {
    auto* args = static_cast<SessionTaskArgs*>(parameter);
    args->result = args->entry(args->argc, args->argv);
    xSemaphoreGive(args->done);
    vTaskSuspend(nullptr);
}
#endif

void initSessionCommon(const rg_hal_config_t* config) {
    gInput = InputState {};
    gExitRequested = false;
    gTouchOverlayVisible = false;
    gOverlayErasePending = false;
    gOverlayEraseFrames = 0;
    gLastTouchMs = 0;
    gMenuMode = false;
    gMenuTouchDown = false;
    gMenuTouchIgnore = false;
    gMenuTouchStartX = 0;
    gMenuTouchStartY = 0;
    gMenuTouchLastX = 0;
    gMenuTouchLastY = 0;
    gMenuTouchStartMs = 0;
    gTouchShoulders = config->shoulder_buttons;
    if (gTouchShoulders) {
        LOG_I(TAG, "Touch L/R overlay buttons: %dx%d (L at %d,%d, R at %d,%d)",
              gTouchLayout.lW, gTouchLayout.lH, gTouchLayout.lX, gTouchLayout.lY, gTouchLayout.rX, gTouchLayout.rY);
    }
    gEventGroup = TaskEventGroup {};
    gEventSubscription = AppEventSubscription {};
    gEventSubscribed = false;
    task_event_group_construct(&gEventGroup);
    if (app_event_subscribe(&gEventSubscription, &gEventGroup) == ERROR_NONE) {
        gEventSubscribed = true;
    } else {
        LOG_W(TAG, "Could not subscribe to app events");
    }

    if (device_get_first_active_by_type(&TOUCH_TYPE, &gInput.touch) != ERROR_NONE) {
        gInput.touch = nullptr;
    }
    startAudio(config->audio_sample_rate, config->audio_channels);
}

} // namespace retrolab_hal

using namespace retrolab_hal;

extern "C" {

bool rg_hal_init(const rg_hal_config_t* config) {
    if (gInitialized || config == nullptr || config->width == 0 || config->height == 0) {
        return false;
    }

    Device* display = nullptr;
    if (device_get_first_active_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) {
        LOG_E(TAG, "No active display");
        return false;
    }
    loadInputOptions();
    gTouchShoulders = config->shoulder_buttons;
    gWidth = config->width;
    gHeight = config->height;

    const int panelWidth = display_get_resolution_x(display);
    const int panelHeight = display_get_resolution_y(display);
    const enum DisplayColorFormat format = display_get_color_format(display);
    const MemoryPolicy framePolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
#ifdef ESP_PLATFORM
    {
        const bool formatSupported = isRgb565Format(format);
        // Touchless, native-landscape, software-bandable RGB565 SPI panels get the direct path
        // (T-Deck Plus). Touch/PPA/hardware-framebuffer panels get the hwfb path; everything else
        // uses the RetroLab fallback presenter.
        const bool directCandidate = rg_hal_get_view_rotation(panelWidth, panelHeight) == 0 && panelWidth > 0 && panelHeight > 0 &&
            formatSupported && display_get_frame_buffer_count(display) == 0 &&
            !display_has_capability(display, DISPLAY_CAPABILITY_SLOW_REFRESH) &&
            !display_has_capability(display, DISPLAY_CAPABILITY_REQUIRES_FULL_FRAME);
        if (directCandidate && setupDirectPresent(display, panelWidth, panelHeight, format)) {
            const size_t frameBytes = static_cast<size_t>(gWidth) * gHeight * sizeof(uint16_t);
            gFramebuffer = nullptr;
            if (frameBytes <= 48 * 1024) {
                // Small core frames (Game Boy 160x144 = 46 KB) fit in internal RAM. Keeping the
                // core's scanline writes internal avoids an uncached PSRAM write pass on S3.
                const MemoryPolicy internalFramePolicy = { .required = 0, .desired = MEMORY_CAPABILITY_INTERNAL, .alignment = 64 };
                gFramebuffer = static_cast<uint16_t*>(memory_alloc_with_policy(frameBytes, &internalFramePolicy));
            }
            if (gFramebuffer == nullptr) {
                gFramebuffer = static_cast<uint16_t*>(memory_alloc_with_policy(frameBytes, &framePolicy));
            }
            if (gFramebuffer == nullptr) {
                LOG_E(TAG, "Could not allocate the %ux%u framebuffer", (unsigned)gWidth, (unsigned)gHeight);
                shutdownDirectPresent();
                return false;
            }
            gRotationTurns = 0;
            // Mark direct mode before session init so startAudio pins to the worker's core.
            gDirectMode = true;
            initSessionCommon(config);
            gInitialized = true;
            LOG_I(TAG, "HAL ready (direct panel): frame %ux%u -> %dx%d at %d,%d on %dx%d, audio %s",
                  (unsigned)gWidth, (unsigned)gHeight, gDirectOutW, gDirectOutH, gDirectOutX, gDirectOutY,
                  panelWidth, panelHeight, rg_hal_audio_active() ? "on" : "off");
            return true;
        }
        // Panels with their own frame buffers (MIPI DSI, RGB) get the async hardware-framebuffer
        // path: the CPU scales/rotates into the panel buffer on a worker core while the emulator
        // runs the next frame. Falls back to the software presenter for other geometries.
        const bool hwFbCandidate = format == DISPLAY_COLOR_FORMAT_RGB565 &&
            display_get_frame_buffer_count(display) >= 2;
        if (hwFbCandidate && setupHwFbPresent(display, panelWidth, panelHeight)) {
            gFramebuffer = static_cast<uint16_t*>(memory_alloc_with_policy(static_cast<size_t>(gWidth) * gHeight * sizeof(uint16_t), &framePolicy));
            if (gFramebuffer == nullptr) {
                LOG_E(TAG, "Could not allocate the %ux%u framebuffer", (unsigned)gWidth, (unsigned)gHeight);
                shutdownHwFbPresent();
                return false;
            }
            gHwFbMode = true;
            initSessionCommon(config);
            gInitialized = true;
            LOG_I(TAG, "HAL ready (hardware framebuffer): frame %ux%u -> %dx%d at %d,%d on %dx%d, rotation %d, audio %s",
                  (unsigned)gWidth, (unsigned)gHeight, gHwFbDstW, gHwFbDstH, gHwFbDstX, gHwFbDstY,
                  panelWidth, panelHeight, gRotationTurns, rg_hal_audio_active() ? "on" : "off");
            return true;
        }
    }
#endif

    if (!setupFallbackPresent(display, panelWidth, panelHeight, format, config->smooth)) {
        LOG_E(TAG, "Display can't be used for the fallback presenter");
        freeFallbackBuffers();
        device_put(display);
        return false;
    }

    const MemoryPolicy presentFramePolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    gFramebuffer = static_cast<uint16_t*>(memory_alloc_with_policy(static_cast<size_t>(gWidth) * gHeight * sizeof(uint16_t), &presentFramePolicy));
    gFrameView = gFramebuffer != nullptr ? pixel_buffer_wrap(gFramebuffer, DISPLAY_COLOR_FORMAT_RGB565, gWidth, gHeight, 0) : nullptr;
    if (gFramebuffer == nullptr || gFrameView == nullptr) {
        LOG_E(TAG, "Could not allocate the %ux%u frame buffer", (unsigned)gWidth, (unsigned)gHeight);
        if (gFrameView != nullptr) { pixel_buffer_free(gFrameView); gFrameView = nullptr; }
        if (gFramebuffer != nullptr) { memory_free(gFramebuffer); gFramebuffer = nullptr; }
        releaseFallbackResources();
        return false;
    }

    initSessionCommon(config);

    gInitialized = true;
    LOG_I(TAG, "HAL ready (fallback): frame %ux%u on %dx%d (%s), rotation %d, frame rect %d,%d %dx%d, overlay %s",
          (unsigned)gWidth, (unsigned)gHeight, panelWidth, panelHeight,
          panelWidth < panelHeight ? "portrait" : "landscape", gRotationTurns,
          gFrameRect.x0, gFrameRect.y0, gFrameRect.width(), gFrameRect.height(),
          gTouchPanelOverlay ? "panel margins" : "frame overlay");
    return true;
}

void rg_hal_shutdown(void) {
    if (!gInitialized) {
        return;
    }
    if (gDirectMode) {
        // Stop the display worker first so it can no longer touch the panel or output frames.
        shutdownDirectPresent();
    } else if (gHwFbMode) {
        shutdownHwFbPresent();
    }
    stopAudio();

    if (gEventSubscribed) {
        app_event_unsubscribe(&gEventSubscription);
        gEventSubscribed = false;
    }
    task_event_group_destruct(&gEventGroup);

    if (gInput.touch != nullptr) {
        device_put(gInput.touch);
        gInput.touch = nullptr;
    }
    if (gDirectMode) {
        if (gFramebuffer != nullptr) {
            memory_free(gFramebuffer);
            gFramebuffer = nullptr;
        }
        gDirectMode = false;
        gInitialized = false;
        gWidth = 0;
        gHeight = 0;
        return;
    }
    if (gHwFbMode) {
        if (gFramebuffer != nullptr) {
            memory_free(gFramebuffer);
            gFramebuffer = nullptr;
        }
        gHwFbMode = false;
        gInitialized = false;
        gWidth = 0;
        gHeight = 0;
        return;
    }
    if (gFrameView != nullptr) {
        pixel_buffer_free(gFrameView);
        gFrameView = nullptr;
    }
    if (gFramebuffer != nullptr) {
        memory_free(gFramebuffer);
        gFramebuffer = nullptr;
    }
    releaseFallbackResources();
    gInitialized = false;
    gWidth = 0;
    gHeight = 0;
    gPresentWidth = 0;
    gPresentHeight = 0;
}

uint16_t* rg_hal_framebuffer(void) { return gFramebuffer; }

uint16_t* rg_hal_acquire_frame(void) {
    gDirectAcquiredSlot = -1;
    gDirectSrcAcquiredSlot = -1;
    if (gInitialized && gDirectMode) {
        if (gDirectOneToOne) {
            const int slot = gDirectNextSlot;
            if (xSemaphoreTake(gDirectFree[slot], pdMS_TO_TICKS(100)) == pdTRUE) {
                gDirectAcquiredSlot = slot;
                return gDirectFrames[slot];
            }
        } else if (gDirectScaledFrames) {
            const int slot = gDirectSrcNextSlot;
            if (xSemaphoreTake(gDirectSrcFree[slot], pdMS_TO_TICKS(100)) == pdTRUE) {
                gDirectSrcAcquiredSlot = slot;
                return gDirectSrcFrames[slot];
            }
        }
    }
    if (gInitialized && gHwFbMode && gHwFbSrcFrames[0] != nullptr && gHwFbSrcFrames[1] != nullptr) {
        for (int attempt = 0; attempt < 2; attempt++) {
            const int slot = gHwFbNextSlot ^ attempt;
            if (xSemaphoreTake(gHwFbSrcFree[slot], pdMS_TO_TICKS(100)) == pdTRUE) {
                gHwFbAcquiredSlot = slot;
                return gHwFbSrcFrames[slot];
            }
        }
        gHwFbAcquiredSlot = -1;
    }
    return gFramebuffer;
}

void rg_hal_discard_frame(void) {
    if (!gInitialized) {
        return;
    }
    if (gHwFbMode && gHwFbAcquiredSlot >= 0) {
        xSemaphoreGive(gHwFbSrcFree[gHwFbAcquiredSlot]);
        gHwFbAcquiredSlot = -1;
    }
    if (gDirectMode) {
        if (gDirectAcquiredSlot >= 0) {
            xSemaphoreGive(gDirectFree[gDirectAcquiredSlot]);
            gDirectAcquiredSlot = -1;
        }
        if (gDirectSrcAcquiredSlot >= 0) {
            xSemaphoreGive(gDirectSrcFree[gDirectSrcAcquiredSlot]);
            gDirectSrcAcquiredSlot = -1;
        }
    }
}

void rg_hal_present(void) {
    if (!gInitialized || gFramebuffer == nullptr) {
        return;
    }
    if (gHwFbMode) {
        presentHwFbFrame();
        return;
    }
    if (gDirectMode) {
        const bool overlayVisible = gInput.touch != nullptr && gTouchOverlayVisible;
        const uint32_t overlayMask = overlayVisible ? gInput.touchMask : 0;
        const bool overlayExit = overlayVisible && gInput.touchExit;
        if (gDirectOneToOne && gDirectAcquiredSlot >= 0) {
            // The core rendered straight into this output slot (acquire_frame): no app-task
            // copy, scale or overlay work. The display worker blends the overlay into its band.
            const int slot = gDirectAcquiredSlot;
            gDirectAcquiredSlot = -1;
            DirectJob job { slot, false, overlayVisible, overlayMask, overlayExit };
            if (xQueueSend(gDirectQueue, &job, 0) != pdTRUE) {
                gDirectDropped.fetch_add(1, std::memory_order_relaxed);
                xSemaphoreGive(gDirectFree[slot]);
                return;
            }
            gDirectNextSlot = slot ^ 1;
            return;
        }
        if (!gDirectOneToOne && gDirectScaledFrames) {
            const int slot = gDirectSrcAcquiredSlot;
            if (slot < 0) {
                gDirectDropped.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            gDirectSrcAcquiredSlot = -1;
            DirectJob job { slot, true, overlayVisible, overlayMask, overlayExit };
            if (xQueueSend(gDirectQueue, &job, 0) != pdTRUE) {
                gDirectDropped.fetch_add(1, std::memory_order_relaxed);
                xSemaphoreGive(gDirectSrcFree[slot]);
                return;
            }
            gDirectSrcNextSlot = slot ^ 1;
            return;
        }
        const int slot = gDirectNextSlot;
        if (xSemaphoreTake(gDirectFree[slot], 0) != pdTRUE) {
            // Both output buffers are still owned by the display worker: drop this frame instead
            // of stalling emulation or audio.
            gDirectDropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const uint64_t composeStart = get_micros_since_boot();
        composeDirectFrame(gDirectFrames[slot]);
        const uint64_t composeEnd = get_micros_since_boot();
        gDirectComposeUs += composeEnd - composeStart;
        gDirectComposeCount++;
        if (gDirectComposeCount >= 300) {
            LOG_I(TAG, "direct compose stats: %u frames, compose %llu us (scale %llu us), dropped %u",
                  (unsigned)gDirectComposeCount,
                  (unsigned long long)(gDirectComposeUs / gDirectComposeCount),
                  (unsigned long long)(gDirectScaleUs / gDirectComposeCount),
                  (unsigned)gDirectDropped.load(std::memory_order_relaxed));
            gDirectComposeUs = 0;
            gDirectScaleUs = 0;
            gDirectComposeCount = 0;
        }
        DirectJob job { slot, false, overlayVisible, overlayMask, overlayExit };
        if (xQueueSend(gDirectQueue, &job, 0) != pdTRUE) {
            gDirectDropped.fetch_add(1, std::memory_order_relaxed);
            xSemaphoreGive(gDirectFree[slot]);
            return;
        }
        gDirectNextSlot ^= 1;
        return;
    }
    presentFallbackFrame();
}

bool rg_hal_present_is_async(void) { return gDirectMode || gHwFbMode; }

uint32_t rg_hal_input(void) {
    if (!gInitialized) {
        return 0;
    }
#ifdef ESP_PLATFORM
    // Every frame loop polls the input, also when emulation is too slow to ever wait for a deadline
    if (get_micros_since_boot() - gLastSleepUs > MAX_US_WITHOUT_SLEEP) {
        vTaskDelay(2);
        gLastSleepUs = get_micros_since_boot();
    }
#endif
    pollInput();
    return gInput.keyMask;
}

uint32_t rg_hal_controller_input(void) {
    return gInput.controllerMask;
}

bool rg_hal_trackball_button_pressed(void) {
    return gInput.trackballButton;
}

uint32_t rg_hal_trackball_directions(void) {
    const uint32_t now = get_millis();
    uint32_t mask = 0;
    if (static_cast<int32_t>(gInput.trackballLeftUntil - now) > 0) mask |= RG_KEY_LEFT;
    if (static_cast<int32_t>(gInput.trackballRightUntil - now) > 0) mask |= RG_KEY_RIGHT;
    if (static_cast<int32_t>(gInput.trackballUpUntil - now) > 0) mask |= RG_KEY_UP;
    if (static_cast<int32_t>(gInput.trackballDownUntil - now) > 0) mask |= RG_KEY_DOWN;
    return mask;
}

int rg_hal_run_session(int (*entry)(int, char**), int argc, char** argv) {
    if (entry == nullptr) {
        return 1;
    }
    rg_hal_detect_rotation(argc, argv);
#ifdef ESP_PLATFORM
    if (portNUM_PROCESSORS <= 1) {
        return entry(argc, argv);
    }
    SessionTaskArgs args { entry, argc, argv, xSemaphoreCreateBinary(), 1 };
    if (args.done == nullptr) {
        return entry(argc, argv);
    }
    TaskHandle_t task = nullptr;
    if (xTaskCreatePinnedToCoreWithCaps(sessionTaskMain, "retrolab_session", SESSION_TASK_STACK, &args, 12, &task, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS &&
        xTaskCreatePinnedToCoreWithCaps(sessionTaskMain, "retrolab_session", SESSION_TASK_STACK, &args, 12, &task, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vSemaphoreDelete(args.done);
        return entry(argc, argv);
    }
    xSemaphoreTake(args.done, portMAX_DELAY);
    vTaskDeleteWithCaps(task);
    vSemaphoreDelete(args.done);
    return args.result;
#else
    return entry(argc, argv);
#endif
}

void rg_hal_request_exit(void) { gExitRequested = true; }

bool rg_hal_exit_requested(void) {
    if (gInitialized) {
        pollEvents();
    }
    return gExitRequested;
}

uint64_t rg_hal_micros(void) { return get_micros_since_boot(); }

void rg_hal_delay_us(uint32_t microseconds) {
    if (microseconds == 0) {
        return;
    }
#ifdef ESP_PLATFORM
    // Sleep for the bulk, then spin out the final millisecond so 1 kHz FreeRTOS tick rounding
    // doesn't push a 60/50 Hz emulation deadline over the next frame. The display worker runs on
    // the other core, so this short spin doesn't delay presentation.
    const uint64_t deadline = get_micros_since_boot() + microseconds;
    while (true) {
        const uint64_t now = get_micros_since_boot();
        if (now >= deadline) {
            break;
        }
        const uint64_t remaining = deadline - now;
        if (remaining > 1500) {
            const TickType_t ticks = static_cast<TickType_t>((remaining - 900) / 1000);
            vTaskDelay(ticks);
            if (ticks > 0) {
                gLastSleepUs = get_micros_since_boot();
            }
        } else {
            while (get_micros_since_boot() < deadline) {
            }
            break;
        }
    }
#else
    const uint32_t ticks = (microseconds + 999) / 1000;
    vTaskDelay(ticks > 0 ? ticks : 1);
#endif
}

void rg_hal_audio_submit(const int16_t* interleaved_samples, size_t frames) {
    if (!gAudio.running.load(std::memory_order_acquire) || interleaved_samples == nullptr || frames == 0) {
        return;
    }
    uint32_t write = gAudio.writeIndex.load(std::memory_order_relaxed);
    const uint32_t read = gAudio.readIndex.load(std::memory_order_acquire);
    const uint32_t freeFrames = AUDIO_RING_FRAMES - (write - read);
    if (frames > freeFrames) {
        if (!gAudio.warnedDrop) {
            gAudio.warnedDrop = true;
            LOG_W(TAG, "Audio ring overflow; dropping audio frames");
        }
        frames = freeFrames; // drop the newest audio instead of blocking the emulator
    }
    if (frames == 0) {
        return;
    }
    const uint8_t channels = gAudio.channels;
    for (size_t i = 0; i < frames; i++) {
        const uint32_t index = (write + static_cast<uint32_t>(i)) & AUDIO_RING_MASK;
        for (uint8_t channel = 0; channel < channels; channel++) {
            gAudio.ring[index * channels + channel] = interleaved_samples[i * channels + channel];
        }
    }
    gAudio.writeIndex.store(write + static_cast<uint32_t>(frames), std::memory_order_release);
    xSemaphoreGive(gAudio.wake);
}

void rg_hal_set_audio_volume(uint8_t percent) {
    gAudio.volume.store(percent > 100 ? 100 : percent, std::memory_order_relaxed);
}

void rg_hal_set_audio_muted(bool muted) {
    gAudio.muted.store(muted, std::memory_order_relaxed);
}

void rg_hal_audio_set_rate_scale(float scale) {
    if (!(scale > 0.0f)) {
        return;
    }
    if (scale < 0.5f) {
        scale = 0.5f;
    } else if (scale > 1.0f) {
        scale = 1.0f;
    }
    gAudio.rateScaleQ16.store(static_cast<uint32_t>(scale * 65536.0f + 0.5f), std::memory_order_relaxed);
}

void rg_hal_set_key_binding(rg_keymap_action_t action, uint32_t key_code) {
    if (static_cast<int>(action) < 0 || static_cast<int>(action) >= RG_SETTINGS_KEYMAP_COUNT || key_code == 0) {
        return;
    }
    gKeyBindings[action] = key_code;
}

uint32_t rg_hal_get_key_binding(rg_keymap_action_t action) {
    if (static_cast<int>(action) < 0 || static_cast<int>(action) >= RG_SETTINGS_KEYMAP_COUNT) {
        return 0;
    }
    return gKeyBindings[action];
}

bool rg_hal_pop_key_press(uint32_t* out_key_code) {
    if (out_key_code == nullptr || gRawKeyCount <= 0) {
        return false;
    }
    *out_key_code = gRawKeyQueue[gRawKeyHead];
    gRawKeyHead = (gRawKeyHead + 1) % RAW_KEY_QUEUE_SIZE;
    gRawKeyCount--;
    return true;
}

size_t rg_hal_keyboard_keys(rg_hal_keyboard_key_t* out_keys, size_t capacity) {
    size_t count = 0;
    for (int i = 0; i < gInput.heldKeyCount; i++) {
        const auto& held = gInput.heldKeys[i];
        if (out_keys != nullptr && count < capacity) {
            out_keys[count] = { held.code, held.modifiers, held.hidKeycode };
        }
        count++;
    }
    return count;
}

void rg_hal_set_menu_mode(bool enabled) {
    if (gMenuMode == enabled) {
        return;
    }
    gMenuMode = enabled;
    gInput.touchMask = 0;
    gInput.touchExit = false;
    gInput.touchPointCount = 0;
    gMenuTouchDown = false;
    if (enabled) {
        gMenuTouchIgnore = true;
        gMenuTouchStartX = 0;
        gMenuTouchStartY = 0;
        gMenuTouchLastX = 0;
        gMenuTouchLastY = 0;
        gMenuTouchStartMs = 0;
        if (gTouchOverlayVisible) {
            hideTouchOverlay();
        }
    } else {
        gMenuTouchIgnore = false;
        gLastTouchMs = get_millis();
        if (gTouchOverlayVisible) {
            hideTouchOverlay();
        }
    }
}

bool rg_hal_menu_touch(bool* down, int* x, int* y, bool* tapped) {
    if (down != nullptr) *down = false;
    if (tapped != nullptr) *tapped = false;
    if (x != nullptr) *x = 0;
    if (y != nullptr) *y = 0;
    if (!gInitialized || !gMenuMode || gInput.touch == nullptr) {
        return false;
    }
    uint16_t rawX = 0;
    uint16_t rawY = 0;
    const bool hasPoint = readFirstTouchPoint(rawX, rawY);
    const uint32_t now = get_millis();

    // Ignore the touch that opened the menu until the finger lifts so its release cannot tap a
    // menu row at the old overlay-button position.
    if (gMenuTouchIgnore) {
        if (!hasPoint) {
            gMenuTouchIgnore = false;
        }
        if (x != nullptr) *x = gMenuTouchLastX;
        if (y != nullptr) *y = gMenuTouchLastY;
        return true;
    }

    if (hasPoint) {
        int cx = 0;
        int cy = 0;
        if (!mapPanelToCore(rawX, rawY, cx, cy)) {
            gMenuTouchDown = false;
            if (x != nullptr) *x = gMenuTouchLastX;
            if (y != nullptr) *y = gMenuTouchLastY;
            return true;
        }
        if (!gMenuTouchDown) {
            gMenuTouchDown = true;
            gMenuTouchStartX = cx;
            gMenuTouchStartY = cy;
            gMenuTouchStartMs = now;
        }
        gMenuTouchLastX = cx;
        gMenuTouchLastY = cy;
        if (down != nullptr) *down = true;
        if (x != nullptr) *x = gMenuTouchLastX;
        if (y != nullptr) *y = gMenuTouchLastY;
        return true;
    }

    if (gMenuTouchDown) {
        gMenuTouchDown = false;
        const int dx = gMenuTouchLastX - gMenuTouchStartX;
        const int dy = gMenuTouchLastY - gMenuTouchStartY;
        const int tapLimit = std::max(10, std::min(gWidth, gHeight) / 10);
        if (dx * dx + dy * dy <= tapLimit * tapLimit && (now - gMenuTouchStartMs) < 1500) {
            if (tapped != nullptr) *tapped = true;
            if (x != nullptr) *x = gMenuTouchLastX;
            if (y != nullptr) *y = gMenuTouchLastY;
        }
    }
    return true;
}

void rg_hal_set_touch_overlay_mode(uint8_t mode) {
    if (mode > 2) {
        mode = 0;
    }
    gTouchOverlayMode = mode;
    if (mode == 1) {
        if (gInput.touch != nullptr && !gMenuMode) {
            gTouchOverlayVisible = true;
            gOverlayErasePending = false;
            gOverlayEraseFrames = 0;
            invalidateTouchOverlayCaches();
        }
    } else {
        hideTouchOverlay();
        invalidateTouchOverlayCaches();
    }
}

uint8_t rg_hal_get_touch_overlay_mode(void) {
    return gTouchOverlayMode;
}

void rg_hal_set_touch_left_handed(bool enabled) {
    if (gTouchLeftHanded == enabled) {
        return;
    }
    gTouchLeftHanded = enabled;
    rebuildTouchLayout();
}

bool rg_hal_get_touch_left_handed(void) {
    return gTouchLeftHanded;
}

void rg_hal_set_frame_skip_mode(uint8_t mode) {
    gFrameSkipMode = mode <= 2 ? mode : 0;
}

uint8_t rg_hal_get_frame_skip_mode(void) {
    return gFrameSkipMode;
}

uint8_t rg_hal_get_scale_mode(void) {
    return gVideoScaleMode;
}

bool rg_hal_audio_active(void) { return gAudio.running.load(std::memory_order_acquire); }

bool rg_hal_user_path(const char* child, char* out_path, size_t out_path_size) {
    if (child == nullptr || out_path == nullptr || out_path_size == 0) {
        return false;
    }
    return app_paths_get_user_data_path(RETROLAB_APP_ID, child, out_path, out_path_size) == ERROR_NONE;
}

bool rg_hal_asset_path(const char* child, char* out_path, size_t out_path_size) {
    if (child == nullptr || out_path == nullptr || out_path_size == 0) {
        return false;
    }
    return app_paths_get_assets_path(RETROLAB_APP_ID, child, out_path, out_path_size) == ERROR_NONE;
}

bool rg_hal_make_user_dir(const char* child) {
    char path[256] = {};
    if (!rg_hal_user_path(child, path, sizeof(path))) {
        return false;
    }
    const error_t error = directory_make(path, true);
    return error == ERROR_NONE || error == ERROR_ALREADY_EXISTS;
}

bool rg_hal_package_user_path(const char* child, char* out_path, size_t out_path_size) {
    if (child == nullptr || out_path == nullptr || out_path_size == 0) {
        return false;
    }
    return app_paths_get_user_data_path(RETROLAB_PACKAGE_ID, child, out_path, out_path_size) == ERROR_NONE;
}

bool rg_hal_make_package_user_dir(const char* child) {
    char base[256] = {};
    if (app_paths_get_user_data_directory(RETROLAB_PACKAGE_ID, base, sizeof(base)) != ERROR_NONE) {
        return false;
    }
    error_t error = directory_make(base, true);
    if (error != ERROR_NONE && error != ERROR_ALREADY_EXISTS) {
        return false;
    }
    if (child == nullptr || child[0] == '\0') {
        return true;
    }
    char path[384] = {};
    if (!rg_hal_package_user_path(child, path, sizeof(path))) {
        return false;
    }
    error = directory_make(path, true);
    return error == ERROR_NONE || error == ERROR_ALREADY_EXISTS;
}

void rg_hal_log(int level, const char* format, ...) {
    if (format == nullptr) {
        return;
    }
    char buffer[256];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    switch (level) {
        case RG_LOG_ERROR:
            LOG_E(TAG, "%s", buffer);
            break;
        case RG_LOG_WARN:
            LOG_W(TAG, "%s", buffer);
            break;
        case RG_LOG_DEBUG:
            LOG_D(TAG, "%s", buffer);
            break;
        case RG_LOG_INFO:
        default:
            LOG_I(TAG, "%s", buffer);
            break;
    }
}

} // extern "C"
