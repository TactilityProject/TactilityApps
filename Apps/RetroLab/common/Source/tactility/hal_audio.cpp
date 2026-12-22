// SPDX-License-Identifier: GPL-3.0-only
/* hal_audio.cpp: part of the Retro Lab Tactility HAL. */
#include "hal_internal.h"

namespace retrolab_hal {

// Cushion for adaptively resampled cores (GBA), in input frames at 32,768 Hz. Playback starts with
// about 100 ms queued: 70 ms stays in the ring and the rest moves into the codec's DMA buffer.
constexpr uint32_t AUDIO_TARGET_FRAMES = 2304;
constexpr uint32_t AUDIO_PREFILL_FRAMES = AUDIO_TARGET_FRAMES + 1024;
// Slowest playback used to rebuild the cushion. The correction is quadratic, so it stays inaudible
// (about 1%) until the cushion is more than half empty.
constexpr double AUDIO_MAX_SLOWDOWN = 0.05;
constexpr double AUDIO_MAX_SPEEDUP = 0.01;
// How fast a backlog overrides the core-reported slowdown, per target's worth of excess audio.
constexpr double AUDIO_BACKLOG_GAIN = 0.15;
constexpr uint64_t AUDIO_STATS_INTERVAL_US = 10000000;

// Corrects the core-reported playback rate to steer the ring's fill level back to the target.
double steerRate(double scale, double fill) {
    const double error = (static_cast<double>(AUDIO_TARGET_FRAMES) - fill) / AUDIO_TARGET_FRAMES;
    if (error > 0.0) {
        return std::max(0.5, scale * (1.0 - AUDIO_MAX_SLOWDOWN * error * error));
    }
    // Normal bursts reach 1.5x the target; only drain a real backlog. The core-reported rate lags
    // when a game returns to full speed, which would otherwise overflow the ring.
    const double excess = std::max(0.0, -error - 0.5);
    return std::max(scale, std::min(scale + excess * AUDIO_BACKLOG_GAIN, 1.0 + AUDIO_MAX_SPEEDUP));
}

void audioTaskMain(void*) {
    AudioStreamHandle handle = nullptr;
    auto tryOpen = [&]() {
        if (handle != nullptr) {
            return;
        }
        const error_t error = audio_stream_open_output(gAudio.streamDevice, &gAudio.streamConfig, &handle);
        if (error != ERROR_NONE) {
            handle = nullptr;
            LOG_W(TAG, "Audio output unavailable (%s); retrying", error_to_string(error));
        }
    };

    tryOpen();
    // Room for the 2x-upsampled output of a full chunk (512 stereo frames).
    int16_t chunk[AUDIO_CHUNK_FRAMES * 4];
    const uint8_t channels = gAudio.channels;
    const uint32_t inputRate = gAudio.inputRate;
    const bool resample = inputRate != AUDIO_STREAM_RATE;
    // 22,050 -> 44,100 is a plain 2x upsample; keep that path fixed and simple so cores at
    // 22.05 kHz stay bit-for-bit stable over long sessions. Other rates (currently GBA's
    // 32.768 kHz) use the adaptive fixed-point resampler.
    const bool upsample2x = resample && static_cast<uint64_t>(inputRate) * 2 == AUDIO_STREAM_RATE;
    const bool adaptiveResample = resample && !upsample2x;
    const uint64_t nominalStepQ32 = resample
        ? (((static_cast<uint64_t>(inputRate) << 32) + AUDIO_STREAM_RATE / 2) / AUDIO_STREAM_RATE)
        : (static_cast<uint64_t>(1) << 32);
    uint64_t stepQ32 = nominalStepQ32;
    const double nominalStep = static_cast<double>(nominalStepQ32);
    int64_t positionQ32 = 0;
    int16_t previous[2] = {};
    bool primed = !adaptiveResample;
    // Estimated time at which everything written so far has been played.
    uint64_t playedUntilUs = 0;
    double averageFill = AUDIO_TARGET_FRAMES;
    uint64_t statsStartUs = get_micros_since_boot();
    uint32_t statsUnderruns = 0;
    uint32_t statsMinFill = AUDIO_RING_FRAMES;
    double statsMinScale = 1.0;

    auto logStats = [&](uint64_t nowUs) {
        if (nowUs - statsStartUs < AUDIO_STATS_INTERVAL_US) {
            return;
        }
        // Idle periods, such as an open menu, have nothing to report.
        if (statsMinFill < AUDIO_RING_FRAMES) {
            LOG_I(TAG, "audio stats: %" PRIu32 " underruns, min queued %" PRIu32 " ms, slowest rate %.1f%%",
                  statsUnderruns, statsMinFill * 1000 / inputRate, statsMinScale * 100.0);
        }
        statsStartUs = nowUs;
        statsUnderruns = 0;
        statsMinFill = AUDIO_RING_FRAMES;
        statsMinScale = 1.0;
    };

    while (!gAudio.stopRequested.load(std::memory_order_acquire)) {
        xSemaphoreTake(gAudio.wake, pdMS_TO_TICKS(50));
        if (gAudio.stopRequested.load(std::memory_order_acquire)) {
            break;
        }
        if (handle == nullptr) {
            previous[0] = 0;
            previous[1] = 0;
            stepQ32 = nominalStepQ32;
            positionQ32 = 0;
            tryOpen();
            if (handle == nullptr) {
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
        }

        // After an underrun (or a pause), rebuild the cushion once instead of continuing with an
        // almost empty ring, where every slow frame would be audible.
        if (adaptiveResample) {
            const uint64_t nowUs = get_micros_since_boot();
            if (primed && nowUs > playedUntilUs) {
                primed = false;
                statsUnderruns++;
            }
            logStats(nowUs);
        }

        while (!gAudio.stopRequested.load(std::memory_order_acquire)) {
            const uint32_t write = gAudio.writeIndex.load(std::memory_order_acquire);
            const uint32_t read = gAudio.readIndex.load(std::memory_order_relaxed);
            const uint32_t available = write - read;
            if (available == 0) {
                break;
            }
            if (!primed) {
                if (available < AUDIO_PREFILL_FRAMES) {
                    break;
                }
                primed = true;
                averageFill = AUDIO_TARGET_FRAMES;
                playedUntilUs = get_micros_since_boot();
            }
            // Adaptive resampling processes smaller input chunks so even at the minimum rate
            // scale the stretched output fits the 512-frame output buffer.
            const size_t maxFrames = adaptiveResample ? (AUDIO_CHUNK_FRAMES / 2) : AUDIO_CHUNK_FRAMES;
            const size_t frames = available < maxFrames ? available : maxFrames;
            const uint8_t volume = gAudio.muted.load(std::memory_order_relaxed)
                ? 0
                : gAudio.volume.load(std::memory_order_relaxed);
            size_t outFrames = frames;
            if (upsample2x) {
                // 22050 -> 44100 is exactly 2x: same linear interpolation as the pre-GBA HAL
                // used, with integer math and no software double arithmetic on the S3.
                for (size_t i = 0; i < frames; i++) {
                    const uint32_t index = (read + static_cast<uint32_t>(i)) & AUDIO_RING_MASK;
                    for (uint8_t channel = 0; channel < channels; channel++) {
                        int16_t sample = gAudio.ring[index * channels + channel];
                        if (volume != 100) {
                            sample = static_cast<int16_t>(static_cast<int32_t>(sample) * volume / 100);
                        }
                        const int16_t mid = static_cast<int16_t>((static_cast<int32_t>(previous[channel]) + sample) / 2);
                        chunk[(i * 2) * channels + channel] = mid;
                        chunk[(i * 2 + 1) * channels + channel] = sample;
                        previous[channel] = sample;
                    }
                }
                outFrames = frames * 2;
            } else if (adaptiveResample) {
                // Rate scale comes directly from the core's measured emulation frame rate
                // (rg_hal_audio_set_rate_scale): 1.0 at full speed (exact nominal step, no pitch
                // modulation), lower only when a heavy core is sustained below real time so the
                // output stays continuous instead of underrunning/crackling. The 8192-frame
                // ring absorbs brief frame-time jitter without any pitch change.
                double scale = static_cast<double>(gAudio.rateScaleQ16.load(std::memory_order_relaxed)) / 65536.0;
                if (scale < 0.5) scale = 0.5;
                if (scale > 1.0) scale = 1.0;
                // Keep the cushion filled: hitches and speeds just below real time drain it.
                averageFill += (static_cast<double>(available) - averageFill) * 0.02;
                scale = steerRate(scale, averageFill);
                statsMinFill = std::min(statsMinFill, available);
                statsMinScale = std::min(statsMinScale, scale);
                stepQ32 = static_cast<uint64_t>(nominalStep * scale + 0.5);
                if (stepQ32 < 1024) {
                    stepQ32 = 1024;
                }
                // Integer fixed-point linear resampler from the core's rate to the codec's
                // 44,100 Hz native rate. Keeping this in the HAL avoids the audio-stream module's
                // per-chunk double-precision resampler on the core that also runs the display
                // worker, and the state carries over between chunks so seams stay click-free.
                outFrames = 0;
                int64_t position = positionQ32;
                while (outFrames < AUDIO_CHUNK_FRAMES * 2) {
                    const int64_t base = position >> 32;
                    if (base + 1 >= static_cast<int64_t>(frames)) {
                        break;
                    }
                    const uint32_t frac = static_cast<uint32_t>(position & 0xFFFFFFFFLL);
                    const int64_t next = base + 1;
                    for (uint8_t channel = 0; channel < channels; channel++) {
                        const int16_t a = base < 0
                            ? previous[channel]
                            : gAudio.ring[((read + static_cast<uint32_t>(base)) & AUDIO_RING_MASK) * channels + channel];
                        const int16_t b = gAudio.ring[((read + static_cast<uint32_t>(next)) & AUDIO_RING_MASK) * channels + channel];
                        const int32_t delta = static_cast<int32_t>(b) - static_cast<int32_t>(a);
                        int32_t sample = static_cast<int32_t>(a) +
                            static_cast<int32_t>((static_cast<int64_t>(delta) * frac) >> 32);
                        if (volume != 100) {
                            sample = sample * volume / 100;
                        }
                        chunk[outFrames * channels + channel] = static_cast<int16_t>(sample);
                    }
                    outFrames++;
                    position += static_cast<int64_t>(stepQ32);
                }
                positionQ32 = position - (static_cast<int64_t>(frames) << 32);
                for (uint8_t channel = 0; channel < channels; channel++) {
                    previous[channel] = gAudio.ring[((read + frames - 1) & AUDIO_RING_MASK) * channels + channel];
                }
            } else {
                for (size_t i = 0; i < frames; i++) {
                    const uint32_t index = (read + static_cast<uint32_t>(i)) & AUDIO_RING_MASK;
                    for (uint8_t channel = 0; channel < channels; channel++) {
                        int16_t sample = gAudio.ring[index * channels + channel];
                        if (volume != 100) {
                            sample = static_cast<int16_t>(static_cast<int32_t>(sample) * volume / 100);
                        }
                        chunk[i * channels + channel] = sample;
                    }
                }
            }
            gAudio.readIndex.store(read + static_cast<uint32_t>(frames), std::memory_order_release);
            const size_t samples = outFrames * channels;

            size_t written = 0;
            const error_t error = audio_stream_write(handle, chunk, samples * sizeof(int16_t), &written, pdMS_TO_TICKS(500));
            playedUntilUs = std::max(playedUntilUs, get_micros_since_boot()) +
                static_cast<uint64_t>(outFrames) * 1000000 / AUDIO_STREAM_RATE;
            if (adaptiveResample) {
                logStats(get_micros_since_boot());
            }
            if (error != ERROR_NONE) {
                audio_stream_close(handle);
                handle = nullptr;
                vTaskDelay(pdMS_TO_TICKS(20));
                break;
            }
        }
    }

    if (handle != nullptr) {
        audio_stream_close(handle);
    }
    gAudio.running.store(false, std::memory_order_release);
    if (gAudio.stopped != nullptr) {
        xSemaphoreGive(gAudio.stopped);
    }
    vTaskSuspend(nullptr); // deleted by stopAudio() after the stopped signal
}

bool startAudio(uint32_t sampleRate, uint8_t channels) {
    if (sampleRate == 0 || (channels != 1 && channels != 2)) {
        return false;
    }
    Device* found = nullptr;
    device_for_each_of_type(&AUDIO_STREAM_TYPE, &found, [](Device* device, void* context) -> bool {
        if (device_is_ready(device) && device_get(device) == ERROR_NONE) {
            *static_cast<Device**>(context) = device;
            return false;
        }
        return true;
    });
    if (found == nullptr) {
        LOG_W(TAG, "No audio output device; running silently");
        return false;
    }

    const MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    gAudio.ring = static_cast<int16_t*>(memory_alloc_with_policy(AUDIO_RING_FRAMES * channels * sizeof(int16_t), &policy));
    if (gAudio.ring == nullptr) {
        LOG_W(TAG, "Could not allocate audio ring; running silently");
        device_put(found);
        return false;
    }
    gAudio.channels = channels;
    gAudio.inputRate = sampleRate;
    gAudio.wake = xSemaphoreCreateBinary();
    gAudio.stopped = xSemaphoreCreateBinary();
    if (gAudio.wake == nullptr || gAudio.stopped == nullptr) {
        if (gAudio.wake != nullptr) vSemaphoreDelete(gAudio.wake);
        if (gAudio.stopped != nullptr) vSemaphoreDelete(gAudio.stopped);
        memory_free(gAudio.ring);
        gAudio.wake = nullptr;
        gAudio.stopped = nullptr;
        gAudio.ring = nullptr;
        device_put(found);
        return false;
    }
    gAudio.writeIndex.store(0, std::memory_order_relaxed);
    gAudio.readIndex.store(0, std::memory_order_relaxed);
    gAudio.rateScaleQ16.store(65536, std::memory_order_relaxed);
    gAudio.stopRequested.store(false, std::memory_order_relaxed);
    gAudio.running.store(true, std::memory_order_relaxed);
    gAudio.warnedDrop = false;
    gAudio.streamDevice = found;
    gAudio.streamConfig = AudioStreamConfig {
        .sample_rate = AUDIO_STREAM_RATE,
        .bits_per_sample = 16,
        .channels = channels,
    };

    TaskHandle_t task = nullptr;
#ifdef ESP_PLATFORM
    // Emulator sessions are pinned to core 1 and both the display worker and audio to core 0,
    // matching the core split used by other direct-rendered Tactility apps. The audio task
    // spends most of its time blocked in audio_stream_write, so it preempts the worker only
    // briefly and never interrupts emulation.
    const int audioCore = 0;
    if (xTaskCreatePinnedToCoreWithCaps(audioTaskMain, "retrolab_audio", AUDIO_TASK_STACK, nullptr, AUDIO_TASK_PRIORITY, &task, audioCore, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS &&
        xTaskCreatePinnedToCoreWithCaps(audioTaskMain, "retrolab_audio", AUDIO_TASK_STACK, nullptr, AUDIO_TASK_PRIORITY, &task, audioCore, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        task = nullptr;
    }
#else
    if (xTaskCreate(audioTaskMain, "retrolab_audio", AUDIO_TASK_STACK, nullptr, AUDIO_TASK_PRIORITY, &task) != pdPASS) {
        task = nullptr;
    }
#endif
    if (task == nullptr) {
        vSemaphoreDelete(gAudio.wake);
        vSemaphoreDelete(gAudio.stopped);
        memory_free(gAudio.ring);
        gAudio.wake = nullptr;
        gAudio.stopped = nullptr;
        gAudio.ring = nullptr;
        gAudio.running.store(false, std::memory_order_relaxed);
        gAudio.streamDevice = nullptr;
        device_put(found);
        LOG_W(TAG, "Could not start audio task; running silently");
        return false;
    }
    gAudio.task = task;
    LOG_I(TAG, "Audio output started: %" PRIu32 " Hz -> %" PRIu32 " Hz, %u channels", sampleRate,
          AUDIO_STREAM_RATE, (unsigned)channels);
    return true;
}

void stopAudio() {
    if (gAudio.task != nullptr) {
        gAudio.stopRequested.store(true, std::memory_order_release);
        if (gAudio.wake != nullptr) {
            xSemaphoreGive(gAudio.wake);
        }
        xSemaphoreTake(gAudio.stopped, portMAX_DELAY);
#ifdef ESP_PLATFORM
        vTaskDeleteWithCaps(gAudio.task);
#else
        vTaskDelete(gAudio.task);
#endif
        gAudio.task = nullptr;
    }
    if (gAudio.streamDevice != nullptr) {
        device_put(gAudio.streamDevice);
        gAudio.streamDevice = nullptr;
    }
    if (gAudio.wake != nullptr) {
        vSemaphoreDelete(gAudio.wake);
        gAudio.wake = nullptr;
    }
    if (gAudio.stopped != nullptr) {
        vSemaphoreDelete(gAudio.stopped);
        gAudio.stopped = nullptr;
    }
    if (gAudio.ring != nullptr) {
        memory_free(gAudio.ring);
        gAudio.ring = nullptr;
    }
    gAudio.running.store(false, std::memory_order_relaxed);
}

} // namespace retrolab_hal
