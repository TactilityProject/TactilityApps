// SPDX-License-Identifier: GPL-3.0-or-later
#include "LocalSynth.h"

#include <tactility/device.h>
#include <tactility/log.h>
#include <tactility/memory.h>

#include <cmath>

namespace {

constexpr auto* TAG = "LocalSynth";

constexpr uint32_t SAMPLE_RATE = 32000;
constexpr uint8_t CHANNELS = 2;
constexpr uint16_t CHUNK_FRAMES = 256;  // 8 ms
constexpr uint16_t QUEUE_LENGTH = 256;  // holds stopAllNotes()' 128 note offs
constexpr uint32_t TASK_STACK_BYTES = 4096;
constexpr UBaseType_t TASK_PRIORITY = 9;

constexpr float VOICE_AMPLITUDE = 7000.0f;
constexpr float ATTACK_STEP = 1.0f / (SAMPLE_RATE * 0.004f);
constexpr float SUSTAIN_LEVEL = 0.55f;
constexpr float DECAY_COEFF = 0.99953f;    // toward SUSTAIN_LEVEL in about 0.2 s
constexpr float RELEASE_COEFF = 0.99856f;  // about 0.15 s to silence
constexpr float SILENCE_LEVEL = 0.001f;

uint32_t noteIncrement(uint8_t note) {
    const double hz = 440.0 * std::pow(2.0, (static_cast<int>(note) - 69) / 12.0);
    return static_cast<uint32_t>(hz * 4294967296.0 / SAMPLE_RATE);
}

// Triangle with a little sawtooth for some brightness, in [-1, 1]
float waveSample(uint32_t phase) {
    const float saw = static_cast<float>(static_cast<int32_t>(phase)) * (1.0f / 2147483648.0f);
    const float triangle = 2.0f * std::fabs(saw) - 1.0f;
    return 0.75f * triangle + 0.25f * saw;
}

} // namespace

LocalSynth::~LocalSynth() {
    stop();
    if (queue_ != nullptr) {
        vQueueDelete(queue_);
        queue_ = nullptr;
    }
}

bool LocalSynth::isAvailable() {
    struct Device* device = nullptr;
    if (device_get_first_by_type(&AUDIO_STREAM_TYPE, &device) != ERROR_NONE || device == nullptr) {
        return false;
    }
    bool supported = false;
    const bool ok = audio_stream_is_supported(device, AUDIO_CODEC_DIR_OUTPUT, &supported) == ERROR_NONE;
    device_put(device);
    return ok && supported;
}

error_t LocalSynth::start(struct TaskEventGroup* wakeGroup, uint32_t wakeBit) {
    if (taskAlive_.load()) {
        return ERROR_INVALID_STATE;
    }
    // The queue lives as long as this object, so send() never sees a deleted queue
    if (queue_ == nullptr) {
        queue_ = xQueueCreate(QUEUE_LENGTH, sizeof(uint32_t));
        if (queue_ == nullptr) {
            return ERROR_OUT_OF_MEMORY;
        }
    }
    xQueueReset(queue_);

    if (device_get_first_by_type(&AUDIO_STREAM_TYPE, &streamDevice_) != ERROR_NONE || streamDevice_ == nullptr) {
        streamDevice_ = nullptr;
        return ERROR_NOT_FOUND;
    }
    const AudioStreamConfig config = {
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = 16,
        .channels = CHANNELS,
    };
    const error_t openResult = audio_stream_open_output(streamDevice_, &config, &stream_);
    if (openResult != ERROR_NONE) {
        LOG_E(TAG, "Opening the audio output failed: %s", error_to_string(openResult));
        device_put(streamDevice_);
        streamDevice_ = nullptr;
        stream_ = nullptr;
        return openResult;
    }

    for (auto& voice : voices_) voice = {};
    bendFactor_ = 1.0f;
    wakeGroup_ = wakeGroup;
    wakeBit_ = wakeBit;
    running_.store(true);
    taskAlive_.store(true);
    if (xTaskCreate(taskMain, "midi-synth", TASK_STACK_BYTES, this, TASK_PRIORITY, nullptr) != pdPASS) {
        running_.store(false);
        taskAlive_.store(false);
        audio_stream_close(stream_);
        stream_ = nullptr;
        device_put(streamDevice_);
        streamDevice_ = nullptr;
        return ERROR_OUT_OF_MEMORY;
    }
    return ERROR_NONE;
}

void LocalSynth::stop() {
    running_.store(false);
    while (taskAlive_.load()) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void LocalSynth::send(uint8_t cmd, uint8_t d1, uint8_t d2) {
    if (queue_ == nullptr || !running_.load()) return;
    const uint32_t message = cmd | (static_cast<uint32_t>(d1) << 8) | (static_cast<uint32_t>(d2) << 16);
    xQueueSend(queue_, &message, 0);
}

void LocalSynth::taskMain(void* context) {
    auto* synth = static_cast<LocalSynth*>(context);
    constexpr MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = alignof(int16_t) };
    auto* chunk = static_cast<int16_t*>(memory_alloc_with_policy(CHUNK_FRAMES * CHANNELS * sizeof(int16_t), &policy));
    bool failed = (chunk == nullptr);
    if (failed) {
        LOG_E(TAG, "Out of memory for the audio buffer");
    }

    // After a stop request, keep rendering until the released notes faded out
    bool releasing = false;
    int fadeChunks = 0;
    while (!failed) {
        if (!synth->running_.load() && !releasing) {
            releasing = true;
            synth->releaseAll();
            fadeChunks = (SAMPLE_RATE / 4) / CHUNK_FRAMES;
        }
        if (releasing && fadeChunks-- <= 0) break;

        uint32_t message;
        while (xQueueReceive(synth->queue_, &message, 0) == pdTRUE) {
            if (!releasing) synth->handleMessage(message);
        }
        synth->render(chunk, CHUNK_FRAMES);

        size_t written = 0;
        const error_t result = audio_stream_write(synth->stream_, chunk, CHUNK_FRAMES * CHANNELS * sizeof(int16_t), &written, portMAX_DELAY);
        if (result != ERROR_NONE) {
            LOG_E(TAG, "Writing to the audio output failed: %s", error_to_string(result));
            failed = true;
        }
    }

    audio_stream_close(synth->stream_);
    synth->stream_ = nullptr;
    device_put(synth->streamDevice_);
    synth->streamDevice_ = nullptr;
    if (chunk != nullptr) memory_free(chunk);

    const bool stoppedByItself = synth->running_.exchange(false);
    struct TaskEventGroup* wakeGroup = synth->wakeGroup_;
    const uint32_t wakeBit = synth->wakeBit_;
    synth->taskAlive_.store(false);
    if (stoppedByItself && wakeGroup != nullptr) {
        task_event_group_signal(wakeGroup, wakeBit);
    }
    vTaskDelete(nullptr);
}

void LocalSynth::handleMessage(uint32_t message) {
    const uint8_t status = message & 0xF0;
    const uint8_t d1 = (message >> 8) & 0x7F;
    const uint8_t d2 = (message >> 16) & 0x7F;
    switch (status) {
        case 0x90:
            if (d2 == 0) noteOff(d1);
            else noteOn(d1, d2);
            break;
        case 0x80:
            noteOff(d1);
            break;
        case 0xB0:
            if (d1 == 120) {  // All Sound Off
                for (auto& voice : voices_) voice.stage = Stage::Off;
            } else if (d1 == 123) {  // All Notes Off
                releaseAll();
            }
            break;
        case 0xE0: {
            const int bend = (static_cast<int>(d2) << 7 | d1) - 8192;
            bendFactor_ = std::pow(2.0f, (bend / 8192.0f) * 2.0f / 12.0f);  // +-2 semitones
            break;
        }
        default:
            break;
    }
}

void LocalSynth::noteOn(uint8_t note, uint8_t velocity) {
    Voice* target = nullptr;
    for (auto& voice : voices_) {
        if (voice.stage != Stage::Off && voice.note == note) {
            target = &voice;
            break;
        }
    }
    if (target == nullptr) {
        for (auto& voice : voices_) {
            if (voice.stage == Stage::Off) {
                target = &voice;
                break;
            }
        }
    }
    if (target == nullptr) {
        // Steal the oldest voice, preferring one that is already released
        for (auto& voice : voices_) {
            if (target == nullptr ||
                (voice.stage == Stage::Release && target->stage != Stage::Release) ||
                ((voice.stage == Stage::Release) == (target->stage == Stage::Release) && voice.age < target->age)) {
                target = &voice;
            }
        }
    }
    if (target->stage == Stage::Off || target->note != note) {
        target->phase = 0;
        target->level = 0.0f;
    }
    target->note = note;
    target->increment = noteIncrement(note);
    target->gain = static_cast<float>(velocity) / 127.0f;
    target->stage = Stage::Attack;
    target->age = ++ageCounter_;
}

void LocalSynth::noteOff(uint8_t note) {
    for (auto& voice : voices_) {
        if (voice.note == note && (voice.stage == Stage::Attack || voice.stage == Stage::Sustain)) {
            voice.stage = Stage::Release;
        }
    }
}

void LocalSynth::releaseAll() {
    for (auto& voice : voices_) {
        if (voice.stage == Stage::Attack || voice.stage == Stage::Sustain) {
            voice.stage = Stage::Release;
        }
    }
}

void LocalSynth::render(int16_t* frames, uint16_t frameCount) {
    for (uint16_t i = 0; i < frameCount * CHANNELS; i++) frames[i] = 0;

    for (auto& voice : voices_) {
        if (voice.stage == Stage::Off) continue;
        const uint32_t increment = static_cast<uint32_t>(static_cast<float>(voice.increment) * bendFactor_);
        const float amplitude = VOICE_AMPLITUDE * voice.gain;
        for (uint16_t frame = 0; frame < frameCount; frame++) {
            switch (voice.stage) {
                case Stage::Attack:
                    voice.level += ATTACK_STEP;
                    if (voice.level >= 1.0f) {
                        voice.level = 1.0f;
                        voice.stage = Stage::Sustain;
                    }
                    break;
                case Stage::Sustain:
                    voice.level = SUSTAIN_LEVEL + (voice.level - SUSTAIN_LEVEL) * DECAY_COEFF;
                    break;
                case Stage::Release:
                    voice.level *= RELEASE_COEFF;
                    if (voice.level < SILENCE_LEVEL) voice.stage = Stage::Off;
                    break;
                case Stage::Off:
                    break;
            }
            if (voice.stage == Stage::Off) break;

            const int32_t sample = static_cast<int32_t>(waveSample(voice.phase) * amplitude * voice.level);
            voice.phase += increment;
            for (uint8_t c = 0; c < CHANNELS; c++) {
                int32_t mixed = frames[frame * CHANNELS + c] + sample;
                if (mixed > INT16_MAX) mixed = INT16_MAX;
                if (mixed < INT16_MIN) mixed = INT16_MIN;
                frames[frame * CHANNELS + c] = static_cast<int16_t>(mixed);
            }
        }
    }
}
