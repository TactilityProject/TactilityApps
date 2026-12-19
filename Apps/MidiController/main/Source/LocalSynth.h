// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/drivers/audio_stream.h>
#include <tactility/freertos/queue.h>
#include <tactility/freertos/task.h>
#include <tactility/concurrent/task_event_group.h>

#include <atomic>
#include <cstdint>

// Polyphonic synth that plays the app's MIDI messages on the device's audio output.
class LocalSynth final {
public:
    LocalSynth() = default;
    LocalSynth(const LocalSynth&) = delete;
    LocalSynth& operator=(const LocalSynth&) = delete;
    ~LocalSynth();

    // True when an audio stream device with an output is present
    static bool isAvailable();

    // Opens the audio output and starts the render task. Call from the app's task.
    // The task signals wakeBit when it stops by itself (e.g. the output was disabled).
    error_t start(struct TaskEventGroup* wakeGroup, uint32_t wakeBit);
    // Fades out, closes the output and waits for the render task to end
    void stop();
    bool isRunning() const { return running_.load(); }

    // Queues a 3-byte MIDI message. Doesn't block, safe on any task.
    void send(uint8_t cmd, uint8_t d1, uint8_t d2);

private:
    static constexpr int VOICE_COUNT = 8;

    enum class Stage : uint8_t { Off, Attack, Sustain, Release };

    struct Voice {
        Stage stage = Stage::Off;
        uint8_t note = 0;
        float gain = 0.0f;       // velocity scaled
        float level = 0.0f;      // envelope
        uint32_t phase = 0;
        uint32_t increment = 0;  // without pitch bend
        uint32_t age = 0;
    };

    Voice voices_[VOICE_COUNT] {};
    float bendFactor_ = 1.0f;
    uint32_t ageCounter_ = 0;

    QueueHandle_t queue_ = nullptr;
    struct Device* streamDevice_ = nullptr;
    AudioStreamHandle stream_ = nullptr;
    struct TaskEventGroup* wakeGroup_ = nullptr;
    uint32_t wakeBit_ = 0;

    std::atomic<bool> running_ {false};     // false requests the task to stop
    std::atomic<bool> taskAlive_ {false};

    static void taskMain(void* context);
    void render(int16_t* frames, uint16_t frameCount);
    void handleMessage(uint32_t message);
    void noteOn(uint8_t note, uint8_t velocity);
    void noteOff(uint8_t note);
    void releaseAll();
};
