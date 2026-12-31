// SPDX-License-Identifier: GPL-3.0-only
#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <tactility/drivers/audio_codec.h>
#include <tactility/freertos/FreeRTOS.h>

static const char* TAG = "screenstreamer_audio";

namespace {

constexpr int16_t kMinVolume = -40 * 256;
constexpr int16_t kBulkMaxVolume = 6 * 256;
constexpr int16_t kBulkVolumeStep = 103;
constexpr int16_t kUacMaxVolume = 0;
constexpr int16_t kUacVolumeStep = 128;
constexpr int16_t kDefaultVolume = -10 * 256;
constexpr size_t kRingBytes = 32768;
constexpr size_t kChunkBytes = 3840; // 20 ms at 48 kHz stereo s16

int volume_percent(int16_t volume) {
    const float db = volume / 256.0f;
    if (db <= -40.0f) return 0;
    if (db <= 0.0f) {
        const float scaled = 100.0f + db * 99.0f / 40.0f;
        return std::clamp(static_cast<int>(scaled + 0.5f), 0, 100);
    }
    return 100;
}

} // namespace

AudioOutput::~AudioOutput() {
    release();
}

error_t AudioOutput::acquire() {
    if (device_ != nullptr) return ERROR_NONE;
    Device* device = nullptr;
    if (device_get_first_active_by_type(&AUDIO_STREAM_TYPE, &device) != ERROR_NONE || device == nullptr) {
        ESP_LOGW(TAG, "no audio stream device");
        return ERROR_NOT_FOUND;
    }
    bool supported = false;
    if (audio_stream_is_supported(device, AUDIO_CODEC_DIR_OUTPUT, &supported) != ERROR_NONE || !supported) {
        ESP_LOGW(TAG, "audio stream has no output codec");
        device_put(device);
        return ERROR_NOT_SUPPORTED;
    }
    device_ = device;
    ring_ = static_cast<uint8_t*>(heap_caps_malloc(kRingBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (ring_ == nullptr) {
        ring_ = static_cast<uint8_t*>(heap_caps_malloc(kRingBytes, MALLOC_CAP_SPIRAM));
    }
    if (ring_ == nullptr) {
        ESP_LOGW(TAG, "no memory for the UAC ring buffer");
        device_put(device_);
        device_ = nullptr;
        return ERROR_OUT_OF_MEMORY;
    }
    ring_capacity_ = kRingBytes;
    chunk_ = static_cast<uint8_t*>(heap_caps_malloc(kChunkBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (chunk_ == nullptr) {
        chunk_ = static_cast<uint8_t*>(heap_caps_malloc(kChunkBytes, MALLOC_CAP_SPIRAM));
    }
    if (chunk_ == nullptr) {
        ESP_LOGW(TAG, "no memory for the audio chunk buffer");
        heap_caps_free(ring_);
        ring_ = nullptr;
        device_put(device_);
        device_ = nullptr;
        return ERROR_OUT_OF_MEMORY;
    }
    return ERROR_NONE;
}

void AudioOutput::release() {
    close();
    if (chunk_ != nullptr) {
        heap_caps_free(chunk_);
        chunk_ = nullptr;
    }
    if (ring_ != nullptr) {
        heap_caps_free(ring_);
        ring_ = nullptr;
    }
    if (device_ != nullptr) {
        device_put(device_);
        device_ = nullptr;
    }
}

bool AudioOutput::open(uint32_t rate, uint8_t bits, uint8_t channels) {
    if (opened_ && rate == rate_ && bits == bits_ && channels == channels_) return true;
    close();
    if (device_ == nullptr) return false;
    const AudioStreamConfig config = {
        .sample_rate = rate,
        .bits_per_sample = bits,
        .channels = channels,
    };
    AudioStreamHandle handle = nullptr;
    const error_t err = audio_stream_open_output(device_, &config, &handle);
    if (err != ERROR_NONE) {
        ESP_LOGW(TAG, "open_output %u Hz %u ch %u bit: %s", static_cast<unsigned>(rate),
                 channels, bits, error_to_string(err));
        return false;
    }
    handle_ = handle;
    opened_ = true;
    rate_ = rate;
    bits_ = bits;
    channels_ = channels;
    applied_ = false;
    apply_volume();
    return true;
}

void AudioOutput::close() {
    if (opened_ && handle_ != nullptr) {
        audio_stream_close(handle_);
        ESP_LOGD(TAG, "closed: uac_rx=%u uac_drop=%u written=%u", static_cast<unsigned>(uac_rx_bytes_),
                 static_cast<unsigned>(uac_drop_bytes_), static_cast<unsigned>(written_bytes_.load()));
    }
    uac_rx_bytes_ = 0;
    uac_drop_bytes_ = 0;
    written_bytes_ = 0;
    handle_ = nullptr;
    opened_ = false;
    rate_ = bits_ = channels_ = 0;
    applied_ = false;
}

void AudioOutput::apply_volume() {
    if (device_ == nullptr) return;
    bool mute = false;
    int16_t volume = 0;
    {
        std::lock_guard<std::mutex> lock(volume_mutex_);
        const bool use_uac = uac_active_.load() && !bulk_active_.load();
        mute = use_uac ? uac_mute_ : bulk_mute_;
        volume = use_uac ? uac_volume_ : bulk_volume_;
    }
    const int percent = volume_percent(volume);
    if (!applied_ || mute != applied_mute_ || percent != applied_volume_) {
        audio_stream_set_volume(device_, AUDIO_CODEC_DIR_OUTPUT, static_cast<float>(percent));
        audio_stream_set_mute(device_, AUDIO_CODEC_DIR_OUTPUT, mute);
        applied_ = true;
        applied_mute_ = mute;
        applied_volume_ = percent;
    }
}

void AudioOutput::uac_started() {
    {
        std::lock_guard<std::mutex> lock(ring_mutex_);
        ring_head_ = ring_tail_ = ring_bytes_ = 0;
    }
    uac_active_ = true;
    uac_started_pending_ = true;
}

void AudioOutput::uac_stopped() {
    uac_active_ = false;
    uac_started_pending_ = false;
    std::lock_guard<std::mutex> lock(ring_mutex_);
    ring_head_ = ring_tail_ = ring_bytes_ = 0;
}

void AudioOutput::uac_received(const uint8_t* pcm, size_t bytes) {
    if (ring_ == nullptr || bytes == 0) return;
    const size_t frame = 4; // stereo s16
    bytes -= bytes % frame;
    std::lock_guard<std::mutex> lock(ring_mutex_);
    uac_rx_bytes_ += bytes;
    if (bytes > ring_capacity_) {
        uac_drop_bytes_ += bytes - ring_capacity_;
        pcm += bytes - ring_capacity_;
        bytes = ring_capacity_;
    }
    while (ring_bytes_ + bytes > ring_capacity_ && ring_bytes_ >= frame) {
        ring_tail_ = (ring_tail_ + frame) % ring_capacity_;
        ring_bytes_ -= frame;
        uac_drop_bytes_ += frame;
    }
    const size_t first = std::min(bytes, ring_capacity_ - ring_head_);
    memcpy(ring_ + ring_head_, pcm, first);
    if (first < bytes) memcpy(ring_, pcm + first, bytes - first);
    ring_head_ = (ring_head_ + bytes) % ring_capacity_;
    ring_bytes_ += bytes;
}

void AudioOutput::set_uac_volume(bool mute, int16_t volume) {
    std::lock_guard<std::mutex> lock(volume_mutex_);
    uac_mute_ = mute;
    uac_volume_ = std::clamp(volume, kMinVolume, kUacMaxVolume);
}

void AudioOutput::set_bulk_volume(bool mute, int16_t volume) {
    std::lock_guard<std::mutex> lock(volume_mutex_);
    bulk_mute_ = mute;
    bulk_volume_ = std::clamp(volume, kMinVolume, kBulkMaxVolume);
}

void AudioOutput::bulk_end() {
    bulk_active_ = false;
}

tab5::Volume AudioOutput::uac_volume() const {
    std::lock_guard<std::mutex> lock(volume_mutex_);
    return {uac_mute_, 0, uac_volume_, kMinVolume, kUacMaxVolume, kUacVolumeStep};
}

tab5::Volume AudioOutput::bulk_volume() const {
    std::lock_guard<std::mutex> lock(volume_mutex_);
    return {bulk_mute_, 0, bulk_volume_, kMinVolume, kBulkMaxVolume, kBulkVolumeStep};
}

void AudioOutput::update() {
    if (uac_started_pending_.exchange(false)) {
        open(44100, 16, 2);
        last_stats_us_ = esp_timer_get_time();
        stats_rx_bytes_ = 0;
        stats_written_bytes_ = 0;
    }
    if (!uac_active_.load() && !bulk_active_.load()) {
        if (opened_) close();
        return;
    }
    apply_volume();
    if (opened_) {
        const int64_t now = esp_timer_get_time();
        if (now - last_stats_us_ >= 5 * 1000 * 1000) {
            const size_t rx = uac_rx_bytes_ - stats_rx_bytes_;
            const size_t written = written_bytes_.load() - stats_written_bytes_;
            ESP_LOGD(TAG, "uac %.1f KB/s rx %.1f KB/s written, dropped %u",
                     rx / 5000.0, written / 5000.0, static_cast<unsigned>(uac_drop_bytes_));
            stats_rx_bytes_ = uac_rx_bytes_;
            stats_written_bytes_ = written_bytes_.load();
            last_stats_us_ = now;
        }
    }
}

void AudioOutput::write_pcm(const uint8_t* pcm, size_t bytes) {
    if (!opened_ || handle_ == nullptr) return;
    size_t offset = 0;
    int stalls = 0;
    while (offset < bytes) {
        const size_t remaining = bytes - offset;
        const size_t chunk = std::min(remaining, kChunkBytes);
        size_t written = 0;
        const error_t err = audio_stream_write(handle_, pcm + offset, chunk, &written,
                                               pdMS_TO_TICKS(100));
        if (written > 0) {
            offset += written;
            written_bytes_ += written;
            stalls = 0;
        }
        if (err != ERROR_NONE && err != ERROR_TIMEOUT) {
            ESP_LOGW(TAG, "audio_stream_write: %s", error_to_string(err));
            return;
        }
        if (err == ERROR_TIMEOUT && written == 0) {
            if (++stalls >= 5) {
                ESP_LOGW(TAG, "audio_stream_write stalled");
                return;
            }
        }
    }
}

void AudioOutput::drain_uac() {
    if (!uac_active_.load() || bulk_active_.load()) return;
    // Tactility's ES838x codec runs at 44.1 kHz natively. Matching that rate avoids the
    // audio stream's linear resampler, which audibly distorts 48 kHz music.
    if (!open(44100, 16, 2)) return;
    if (chunk_ == nullptr) return;
    // Bound each drain so the audio task returns to its loop: that is where volume changes
    // are applied, queued bulk jobs are handled and a stop request is noticed. A fast play-
    // back stream keeps the ring continuously non-empty, so draining until it is empty would
    // never return.
    for (int i = 0; i < 2; i++) {
        size_t bytes = 0;
        {
            std::lock_guard<std::mutex> lock(ring_mutex_);
            if (ring_bytes_ < 4) break;
            bytes = std::min(ring_bytes_, kChunkBytes);
            bytes -= bytes % 4;
            const size_t first = std::min(bytes, ring_capacity_ - ring_tail_);
            memcpy(chunk_, ring_ + ring_tail_, first);
            if (first < bytes) memcpy(chunk_ + first, ring_, bytes - first);
            ring_tail_ = (ring_tail_ + bytes) % ring_capacity_;
            ring_bytes_ -= bytes;
        }
        if (bytes == 0) break;
        write_pcm(chunk_, bytes);
    }
}

void AudioOutput::write_bulk(const uint32_t sample_rate, uint8_t bits, uint8_t channels,
                             const uint8_t* pcm, size_t bytes) {
    bulk_active_ = true;
    if (!open(sample_rate, bits, channels)) return;
    write_pcm(pcm, bytes);
}
