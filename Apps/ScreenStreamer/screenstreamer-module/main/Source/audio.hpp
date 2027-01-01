// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <atomic>
#include <cstdint>
#include <cstddef>
#include <mutex>

#include <tactility/device.h>
#include <tactility/error.h>
#include <tactility/drivers/audio_stream.h>

#include <cstdint>

#include "screenstreamer_protocol.hpp"

// Plays UAC 2.0 packets and bulk-audio protocol PCM through Tactility's audio stream.
// The audio task owns open/write/close; other tasks only touch atomics and the ring buffer.
class AudioOutput {
public:
    AudioOutput() = default;
    ~AudioOutput();

    error_t acquire();
    void release();

    // Device task callbacks / control endpoint
    void uac_started();
    void uac_stopped();
    void uac_received(const uint8_t* pcm, size_t bytes);
    void set_uac_volume(bool mute, int16_t volume);
    void set_bulk_volume(bool mute, int16_t volume);
    void bulk_end();
    tab5::Volume uac_volume() const;
    tab5::Volume bulk_volume() const;

    // Audio task
    void update();
    void drain_uac();
    void write_bulk(const uint32_t sample_rate, uint8_t bits, uint8_t channels,
                    const uint8_t* pcm, size_t bytes);

private:
    bool open(uint32_t rate, uint8_t bits, uint8_t channels);
    void close();
    void write_pcm(const uint8_t* pcm, size_t bytes);
    void apply_volume();

    Device* device_ = nullptr;
    AudioStreamHandle handle_ = nullptr;
    bool opened_ = false;
    uint32_t rate_ = 0;
    uint8_t bits_ = 0;
    uint8_t channels_ = 0;

    std::atomic<bool> uac_active_{false};
    std::atomic<bool> bulk_active_{false};
    std::atomic<bool> uac_started_pending_{false};
    std::atomic<bool> close_pending_{false};

    mutable std::mutex volume_mutex_;
    bool uac_mute_ = false;
    int16_t uac_volume_ = -10 * 256;
    bool bulk_mute_ = false;
    int16_t bulk_volume_ = -10 * 256;
    bool applied_ = false;
    bool applied_mute_ = false;
    int applied_volume_ = -1;

    std::mutex ring_mutex_;
    uint8_t* ring_ = nullptr;
    uint8_t* chunk_ = nullptr;
    size_t ring_capacity_ = 0;
    size_t ring_head_ = 0;
    size_t ring_tail_ = 0;
    size_t ring_bytes_ = 0;
    size_t uac_rx_bytes_ = 0;
    size_t uac_drop_bytes_ = 0;
    std::atomic<size_t> written_bytes_{0};
    int64_t last_stats_us_ = 0;
    size_t stats_rx_bytes_ = 0;
    size_t stats_written_bytes_ = 0;
};
