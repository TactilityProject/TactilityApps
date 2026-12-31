// SPDX-License-Identifier: GPL-3.0-only
/*
 * Device side of the Tactility Screen Streamer protocol (PC App mode).
 *
 * The high-speed USB stack is based on the MIT-licensed usb_device library from
 * esp-devkit by Hiroki Kawakami (see third_party/usb_device). The wire protocol
 * and event queue are from Tab5-Screen-Streamer (MIT, see LICENSE-Tab5-Screen-Streamer.txt).
 */
#include "streamer.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_timer.h>

#include <tactility/device.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/drivers/power_supply.h>
#include <tactility/drivers/touch.h>
#include <tactility/freertos/FreeRTOS.h>
#include <tactility/freertos/queue.h>
#include <tactility/freertos/semphr.h>
#include <tactility/freertos/task.h>

#include "audio.hpp"
#include "displaylink.hpp"
#include "gud.hpp"
#include "monitor.hpp"
#include "panel.hpp"
#include "tab5_events.hpp"
#include "screenstreamer_protocol.hpp"
#include "trackpad.hpp"
#include "usb_device.hpp"
#include "usb_device_hid.hpp"
#include "usb_device_uac.hpp"
#include "usb_device_vendor.hpp"

static const char* TAG = "screenstreamer";

namespace screenstreamer {

namespace {

constexpr uint16_t kPanelWidth = 720;
constexpr uint16_t kPanelHeight = 1280;
constexpr int kLogicalWidth = kPanelHeight; // landscape orientation 1
constexpr int kLogicalHeight = kPanelWidth;
constexpr uint8_t kFramebuffers = 2;
constexpr uint8_t kSwapWindow = 2;
constexpr uint16_t kDirectAlign = 16;
constexpr uint16_t kBlitMaxSize = 1280;
constexpr uint16_t kMaxFps = 60;
constexpr uint32_t kControlBytes = 512;
constexpr uint32_t kVideoBytes = 16 * 65024;
constexpr uint32_t kAudioBytes = 16384;
constexpr int kVideoSlots = 2;
constexpr int kAudioSlots = 2;
constexpr size_t kBufferAlignment = 128;
constexpr int64_t kStatsPeriodUs = 5 * 1000 * 1000;

constexpr char kControlGuid[] = "{17A6BA36-2C39-40B2-941A-42436642AF2C}";
constexpr char kVideoGuid[] = "{65B4EEDE-ACA0-4045-803A-B2454CFF9993}";
constexpr char kAudioGuid[] = "{2F8AB360-5EA4-4EA4-A2C7-6055646488D6}";

enum class SlotOwner : uint8_t { Idle, Usb, Worker };

struct Slot {
    usb_device::Transfer transfer = {};
    class Receiver* receiver = nullptr;
    std::atomic<SlotOwner> owner{SlotOwner::Idle};
};

struct Receiver {
    tab5::Channel channel = tab5::Channel::Video;
    uint32_t slot_bytes = 0;
    uint32_t caps = 0;
    std::shared_ptr<usb_device::Vendor> vendor;
    Slot slots[kVideoSlots] = {};
    int slot_count = 0;
    bool active = false;
};

struct State {
    std::unique_ptr<usb_device::Device> device;
    std::shared_ptr<usb_device::Vendor> control;
    Receiver video;
    Receiver audio;
    usb_device::Transfer control_transfer = {};
    uint8_t* control_buffer = nullptr;

    ScreenStreamerMode mode = SCREENSTREAMER_MODE_PC_APP;
    uint32_t options = SCREENSTREAMER_OPTION_ALL;
    bool usb_audio = true;
    std::unique_ptr<UsbMonitorMode> monitor;
    std::atomic<bool> monitor_active{false};
    StreamPanel panel;
    std::mutex panel_mutex;
    std::atomic<bool> overlay_visible{false};
    std::atomic<bool> host_display_on{true};
    QueueHandle_t video_queue = nullptr;
    TaskHandle_t video_task = nullptr;
    SemaphoreHandle_t video_exited = nullptr;

    AudioOutput audio_out;
    std::shared_ptr<usb_device::UacSpeaker> speaker;
    QueueHandle_t audio_queue = nullptr;
    TaskHandle_t audio_task = nullptr;
    SemaphoreHandle_t audio_exited = nullptr;

    std::shared_ptr<usb_device::Hid> mouse;
    std::shared_ptr<usb_device::Hid> keyboard;
    Trackpad trackpad;
    std::mutex mouse_mutex;
    bool mouse_retry_pending = false;
    usb_device::MouseReport mouse_retry_report = {};
    bool touch_present = false;
    bool touch_enabled = false;
    bool keyboard_option = false;
    bool keyboard_enabled = false;
    Device* touch = nullptr;
    TaskHandle_t touch_task = nullptr;
    SemaphoreHandle_t touch_exited = nullptr;
    std::mutex touch_mutex;
    std::atomic<uint8_t> touch_mode{static_cast<uint8_t>(tab5::InputMode::None)};
    std::atomic<bool> exit_requested{false};
    int last_touch_count = -1;
    tab5::TouchPoint last_touch_points[10] = {};

    Device* keyboard_device = nullptr;
    TaskHandle_t keyboard_task = nullptr;
    SemaphoreHandle_t keyboard_exited = nullptr;
    std::mutex keyboard_mutex;
    std::atomic<uint8_t> keyboard_mode{static_cast<uint8_t>(tab5::InputMode::None)};
    tab5::KeyEvent key_state = {};
    bool key_retry_pending = false;
    tab5::KeyEvent key_retry_state = {};

    Tab5Events events;
    std::mutex session_mutex;
    std::atomic<bool> waiting_redraw{false};
    std::atomic<uint32_t> session{0};
    std::atomic<uint32_t> sessions{0};
    std::atomic<uint32_t> swaps{0};
    std::atomic<uint64_t> bytes{0};
    std::atomic<bool> configured{false};
    std::atomic<bool> suspended{false};
    std::atomic<bool> restart_requested{false};
    bool usb_a_5v_restore = true;
    bool usb_a_5v_changed = false;
    std::atomic<int64_t> last_rx_us{0};
    std::atomic<int64_t> stats_start_us{0};
    std::atomic<uint64_t> stats_bytes{0};
    std::atomic<uint32_t> stats_swaps{0};
    std::atomic<bool> running{false};
};

// Allocated in start() and deleted in stop() so the module ELF has no global C++
// objects with destructors (the firmware's ELF loader has no __cxa_atexit support).
State* s_state = nullptr;
State* s_published = nullptr;
std::atomic_flag s_state_lock = ATOMIC_FLAG_INIT;

void lock_state() {
    while (s_state_lock.test_and_set(std::memory_order_acquire)) {
    }
}

void unlock_state() {
    s_state_lock.clear(std::memory_order_release);
}

struct VideoJob {
    Slot* slot;
    const uint8_t* data;
    uint32_t length;
    uint32_t session;
};

struct AudioJob {
    Slot* slot;
    const uint8_t* data;
    uint32_t length;
    uint32_t session;
};

constexpr int kVideoTaskPriority = 6;
constexpr int kVideoTaskCore = 0;
constexpr uint32_t kVideoTaskStack = 8192;
constexpr int kAudioTaskPriority = 6;
constexpr int kAudioTaskCore = 1;
constexpr uint32_t kAudioTaskStack = 8192;
constexpr int kTouchTaskPriority = 4;
constexpr int kTouchTaskCore = 1;
constexpr uint32_t kTouchTaskStack = 4096;
constexpr int kKeyboardTaskPriority = 4;
constexpr int kKeyboardTaskCore = 1;
constexpr uint32_t kKeyboardTaskStack = 4096;
constexpr int kMaxTouchPoints = 10;
// The module reports and is held in landscape orientation 1 (rotation 90).
constexpr uint8_t kOrientation = 1;

void update_stats(uint32_t bytes) {
    s_state->bytes += bytes;
    s_state->stats_bytes += bytes;
    const int64_t now = esp_timer_get_time();
    int64_t start = s_state->stats_start_us.load();
    if (start == 0) {
        s_state->stats_start_us = now;
        return;
    }
    if (now - start < kStatsPeriodUs) return;
    const double seconds = (now - start) / 1e6;
    ESP_LOGD(TAG, "%.1f swaps/s, %.1f MB/s", s_state->stats_swaps.load() / seconds,
             s_state->stats_bytes.load() / seconds / 1e6);
    s_state->stats_start_us = now;
    s_state->stats_bytes = 0;
    s_state->stats_swaps = 0;
}

void send_info(uint32_t seq) {
    tab5::Info info = {};
    info.protocol_version = tab5::kProtocolVersion;
    info.panel_width = kPanelWidth;
    info.panel_height = kPanelHeight;
    info.framebuffers = kFramebuffers;
    info.swap_window = kSwapWindow;
    info.max_message[static_cast<int>(tab5::Channel::Control)] = kControlBytes;
    info.max_message[static_cast<int>(tab5::Channel::Video)] = kVideoBytes;
    info.max_message[static_cast<int>(tab5::Channel::Audio)] = kAudioBytes;
    info.audio_max_rate = 44100;
    info.encodings = 1u << static_cast<int>(tab5::Encoding::Jpeg) |
                     1u << static_cast<int>(tab5::Encoding::Raw) |
                     1u << static_cast<int>(tab5::Encoding::Lz4);
    info.direct_align = kDirectAlign;
    info.blit_max_width = kBlitMaxSize;
    info.blit_max_height = kBlitMaxSize;
    info.pixel_format = static_cast<uint8_t>(tab5::PixelFormat::Rgb565);
    info.orientation = kOrientation; // landscape: the panel is native portrait (matches LVGL rotation 90)
    info.epoch = 1;
    info.max_fps = kMaxFps;
    for (int i = 0; i < tab5::kInputTargets; i++) info.input_mode[i] = 0;
    info.volume[static_cast<int>(tab5::Stream::Uac)] = s_state->audio_out.uac_volume();
    info.volume[static_cast<int>(tab5::Stream::Bulk)] = s_state->audio_out.bulk_volume();
    const bool overlay = s_state->overlay_visible.load();
    info.overlay.visible = overlay ? 1 : 0;
    info.overlay.stream = overlay ? tab5::Rect{0, 0, 0, 0}
                                   : tab5::Rect{0, 0, kPanelWidth, kPanelHeight};
    info.brightness = static_cast<uint8_t>(s_state->panel.brightness_percent());
    info.input_mode[static_cast<int>(tab5::InputTarget::Touch)] = s_state->touch_mode.load();
    info.input_mode[static_cast<int>(tab5::InputTarget::Keyboard)] = s_state->keyboard_mode.load();
    s_state->events.send(tab5::Type::Info, seq, &info, sizeof(info), info.epoch);
}

void reset_touch_state() {
    std::lock_guard<std::mutex> lock(s_state->touch_mutex);
    s_state->last_touch_count = -1;
    memset(s_state->last_touch_points, 0, sizeof(s_state->last_touch_points));
}

void send_touch_event(const tab5::TouchPoint* points, int count) {
    uint8_t payload[sizeof(tab5::TouchEvent) + kMaxTouchPoints * sizeof(tab5::TouchPoint)] = {};
    const tab5::TouchEvent event = {static_cast<uint8_t>(count), {}};
    memcpy(payload, &event, sizeof(event));
    if (count > 0) {
        memcpy(payload + sizeof(event), points, count * sizeof(tab5::TouchPoint));
    }
    s_state->events.send(tab5::Type::Touch, 0, payload, sizeof(event) + count * sizeof(tab5::TouchPoint));
}

void send_mouse_report_locked(const usb_device::MouseReport& report) {
    if (!s_state->mouse) return;
    const esp_err_t err = s_state->mouse->send(&report, sizeof(report));
    if (err == ESP_OK) {
        s_state->mouse_retry_pending = false;
    } else if (err == ESP_ERR_NO_MEM) {
        s_state->mouse_retry_report = report;
        s_state->mouse_retry_pending = true;
    } else {
        s_state->mouse_retry_pending = false;
        if (err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "mouse report: %s", esp_err_to_name(err));
        }
    }
}

void send_mouse_report(const usb_device::MouseReport& report) {
    if (s_state == nullptr) return;
    std::lock_guard<std::mutex> lock(s_state->mouse_mutex);
    send_mouse_report_locked(report);
}

void retry_mouse_report() {
    if (s_state == nullptr) return;
    std::lock_guard<std::mutex> lock(s_state->mouse_mutex);
    if (!s_state->mouse_retry_pending) return;
    send_mouse_report_locked(s_state->mouse_retry_report);
}

void set_touch_mode(tab5::InputMode mode) {
    const uint8_t next = static_cast<uint8_t>(mode);
    if (s_state->touch_mode.load() == next) return;
    const uint8_t previous = s_state->touch_mode.exchange(next);
    if (previous == static_cast<uint8_t>(tab5::InputMode::Event)) {
        reset_touch_state();
        if (s_state->session.load() != 0) send_touch_event(nullptr, 0);
    }
    s_state->trackpad.set_active(mode == tab5::InputMode::Hid);
    reset_touch_state();
    const tab5::InputModeMessage message = {
        static_cast<uint8_t>(tab5::InputTarget::Touch), next, 0};
    s_state->events.send(tab5::Type::InputMode, 0, &message, sizeof(message));
}

// Caller holds keyboard_mutex.
void send_keyboard_report_locked(const tab5::KeyEvent& state) {
    if (!s_state->keyboard) return;
    const esp_err_t err = s_state->keyboard->send(&state, sizeof(state));
    if (err == ESP_OK) {
        s_state->key_retry_pending = false;
    } else if (err == ESP_ERR_NO_MEM) {
        s_state->key_retry_state = state;
        s_state->key_retry_pending = true;
    } else {
        s_state->key_retry_pending = false;
        if (err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "keyboard report: %s", esp_err_to_name(err));
        }
    }
}

void retry_key_state() {
    if (s_state == nullptr) return;
    std::lock_guard<std::mutex> lock(s_state->keyboard_mutex);
    if (!s_state->keyboard || !s_state->key_retry_pending) return;
    send_keyboard_report_locked(s_state->key_retry_state);
}

// Caller holds keyboard_mutex.
void send_key_state_locked() {
    const auto mode = static_cast<tab5::InputMode>(s_state->keyboard_mode.load());
    if (mode == tab5::InputMode::Event && s_state->session.load() != 0) {
        s_state->events.send(tab5::Type::Key, 0, &s_state->key_state, sizeof(s_state->key_state));
    } else if (mode == tab5::InputMode::Hid && s_state->keyboard) {
        send_keyboard_report_locked(s_state->key_state);
    }
}

void handle_key_event(uint8_t hid_modifier, uint8_t hid_keycode, bool pressed) {
    if (hid_keycode == 0) return;
    std::lock_guard<std::mutex> lock(s_state->keyboard_mutex);
    tab5::KeyEvent next = s_state->key_state;
    if (pressed) {
        next.modifiers = hid_modifier;
        bool present = false;
        for (int i = 0; i < 6; i++) {
            if (next.keys[i] == hid_keycode) present = true;
        }
        if (!present) {
            for (int i = 0; i < 6; i++) {
                if (next.keys[i] == 0) {
                    next.keys[i] = hid_keycode;
                    break;
                }
            }
        }
    } else {
        for (int i = 0; i < 6; i++) {
            if (next.keys[i] != hid_keycode) continue;
            for (int j = i; j < 5; j++) next.keys[j] = next.keys[j + 1];
            next.keys[5] = 0;
            break;
        }
        bool any = false;
        for (int i = 0; i < 6; i++) {
            if (next.keys[i] != 0) any = true;
        }
        if (!any) next.modifiers = 0;
    }
    if (memcmp(&next, &s_state->key_state, sizeof(next)) == 0) return;
    s_state->key_state = next;
    send_key_state_locked();
}

void set_keyboard_mode(tab5::InputMode mode) {
    std::lock_guard<std::mutex> lock(s_state->keyboard_mutex);
    const uint8_t next = static_cast<uint8_t>(mode);
    if (s_state->keyboard_mode.load() == next) return;
    const uint8_t previous = s_state->keyboard_mode.exchange(next);
    static constexpr tab5::KeyEvent kReleased = {};
    const bool held = memcmp(&s_state->key_state, &kReleased, sizeof(kReleased)) != 0;
    if (previous == static_cast<uint8_t>(tab5::InputMode::Event)) {
        if (held && s_state->session.load() != 0) {
            s_state->events.send(tab5::Type::Key, 0, &kReleased, sizeof(kReleased));
        }
    } else if (previous == static_cast<uint8_t>(tab5::InputMode::Hid) && s_state->keyboard) {
        const tab5::KeyEvent released = {};
        send_keyboard_report_locked(released);
    }
    s_state->key_state = {};
    const tab5::InputModeMessage message = {
        static_cast<uint8_t>(tab5::InputTarget::Keyboard), next, 0};
    s_state->events.send(tab5::Type::InputMode, 0, &message, sizeof(message));
}

void reset_input_modes() {
    set_touch_mode(s_state->touch_enabled ? tab5::InputMode::Hid : tab5::InputMode::None);
    set_keyboard_mode(s_state->keyboard_enabled ? tab5::InputMode::Hid : tab5::InputMode::None);
}

void send_overlay_event(bool visible) {
    const tab5::OverlayEvent event = {
        static_cast<uint8_t>(visible ? 1 : 0), 0,
        visible ? tab5::Rect{0, 0, 0, 0} : tab5::Rect{0, 0, kPanelWidth, kPanelHeight}};
    s_state->events.send(tab5::Type::Overlay, 0, &event, sizeof(event));
}

bool overlay_active() {
    if (s_state->mode == SCREENSTREAMER_MODE_PC_APP) return s_state->session.load() != 0;
    return s_state->monitor_active.load();
}

void open_overlay() {
    if (s_state->overlay_visible.exchange(true)) return;
    s_state->trackpad.set_active(false);
    if (s_state->mode == SCREENSTREAMER_MODE_PC_APP &&
        s_state->touch_mode.load() == static_cast<uint8_t>(tab5::InputMode::Event) &&
        s_state->session.load() != 0) {
        send_touch_event(nullptr, 0);
    }
    reset_touch_state();
    {
        std::lock_guard<std::mutex> lock(s_state->panel_mutex);
        s_state->panel.set_power(true);
        s_state->panel.show_overlay(s_state->configured.load() && !s_state->suspended.load(),
                                    overlay_active(), 0);
    }
    send_overlay_event(true);
    ESP_LOGI(TAG, "overlay opened");
}

void close_overlay() {
    if (!s_state->overlay_visible.exchange(false)) return;
    reset_touch_state();
    s_state->trackpad.set_active(
        s_state->touch_mode.load() == static_cast<uint8_t>(tab5::InputMode::Hid));
    {
        std::lock_guard<std::mutex> lock(s_state->panel_mutex);
        s_state->panel.set_power(s_state->host_display_on.load());
        s_state->panel.hide_overlay();
        if (s_state->mode == SCREENSTREAMER_MODE_PC_APP && s_state->session.load() == 0) {
            s_state->panel.show_waiting(s_state->configured.load() && !s_state->suspended.load());
        }
    }
    send_overlay_event(false);
    const tab5::Rect damage = {0, 0, kPanelWidth, kPanelHeight};
    s_state->events.send(tab5::Type::Damage, 0, &damage, sizeof(damage));
    if (s_state->mode != SCREENSTREAMER_MODE_PC_APP && s_state->monitor) {
        s_state->monitor->mark_dirty();
    }
    ESP_LOGI(TAG, "overlay closed");
}

void redraw_overlay(int pressed_button) {
    if (!s_state->overlay_visible.load()) return;
    std::lock_guard<std::mutex> lock(s_state->panel_mutex);
    s_state->panel.show_overlay(s_state->configured.load() && !s_state->suspended.load(),
                                overlay_active(), pressed_button);
}

// Caller holds session_mutex.
void end_session_locked() {
    if (s_state->session.exchange(0) != 0) {
        if (s_state->overlay_visible.exchange(false)) {
            reset_touch_state();
            s_state->trackpad.set_active(
                s_state->touch_mode.load() == static_cast<uint8_t>(tab5::InputMode::Hid));
            send_overlay_event(false);
        }
        reset_touch_state();
        s_state->audio_out.bulk_end();
        reset_input_modes();
        s_state->host_display_on = true;
        s_state->waiting_redraw = true;
        ESP_LOGI(TAG, "session closed");
    }
}

void end_session() {
    std::lock_guard<std::mutex> lock(s_state->session_mutex);
    end_session_locked();
}

void open_session(uint32_t seq) {
    std::lock_guard<std::mutex> lock(s_state->session_mutex);
    end_session_locked();
    reset_input_modes();
    reset_touch_state();
    s_state->waiting_redraw = false;
    s_state->host_display_on = true;
    {
        std::lock_guard<std::mutex> panel_lock(s_state->panel_mutex);
        s_state->panel.set_power(true);
    }
    s_state->events.clear();
    s_state->last_rx_us = esp_timer_get_time();
    uint32_t id = ++s_state->sessions;
    if (id == 0) id = ++s_state->sessions;
    s_state->session = id;
    ESP_LOGI(TAG, "session %u opened", static_cast<unsigned>(id));
    send_info(seq);
}

void handle_control(const tab5::MsgHeader& header, const uint8_t* payload) {
    switch (static_cast<tab5::Type>(header.type)) {
        case tab5::Type::Open:
            open_session(header.seq);
            return;
        case tab5::Type::Close:
            end_session();
            return;
        case tab5::Type::KeepAlive:
            return;
        case tab5::Type::SetInputMode: {
            tab5::InputModeMessage message;
            if (header.length != sizeof(message)) break;
            memcpy(&message, payload, sizeof(message));
            if (!s_state->session) return;
            if (message.target >= tab5::kInputTargets ||
                message.mode > static_cast<uint8_t>(tab5::InputMode::Hid)) {
                s_state->events.error(tab5::Channel::Control, tab5::ErrorCode::Unsupported, header.seq);
                return;
            }
            if (message.target == static_cast<uint8_t>(tab5::InputTarget::Touch)) {
                if (!s_state->touch_enabled) {
                    s_state->events.error(tab5::Channel::Control, tab5::ErrorCode::Unsupported, header.seq);
                    return;
                }
                set_touch_mode(static_cast<tab5::InputMode>(message.mode));
                return;
            }
            if (!s_state->keyboard_enabled) {
                s_state->events.error(tab5::Channel::Control, tab5::ErrorCode::Unsupported, header.seq);
                return;
            }
            set_keyboard_mode(static_cast<tab5::InputMode>(message.mode));
            return;
        }
        case tab5::Type::SetVolume: {
            tab5::VolumeMessage message;
            if (header.length != sizeof(message)) break;
            memcpy(&message, payload, sizeof(message));
            if (message.stream != static_cast<uint8_t>(tab5::Stream::Bulk)) {
                s_state->events.error(tab5::Channel::Control, tab5::ErrorCode::Unsupported, header.seq);
                return;
            }
            s_state->audio_out.set_bulk_volume(message.mute != 0, message.volume);
            const tab5::Volume volume = s_state->audio_out.bulk_volume();
            const tab5::VolumeMessage reply = {
                static_cast<uint8_t>(tab5::Stream::Bulk), static_cast<uint8_t>(volume.mute), volume.volume};
            s_state->events.send(tab5::Type::Volume, 0, &reply, sizeof(reply));
            return;
        }
        case tab5::Type::SetBrightness: {
            tab5::ByteEvent message;
            if (header.length != sizeof(message)) break;
            memcpy(&message, payload, sizeof(message));
            if (!s_state->session) return;
            const uint8_t value = message.value > 100 ? 100 : message.value;
            s_state->panel.set_brightness_percent(value);
            const tab5::ByteEvent event = {value, {}};
            s_state->events.send(tab5::Type::Brightness, 0, &event, sizeof(event));
            return;
        }
        default:
            break;
    }
    s_state->events.error(tab5::Channel::Control, tab5::ErrorCode::Malformed, header.seq);
}

void control_received(const uint8_t* data, uint32_t length) {
    s_state->last_rx_us = esp_timer_get_time();
    uint32_t bad_seq = 0;
    const bool ok = tab5::for_each_message(
        data, length, &bad_seq,
        [](const tab5::MsgHeader& header, const uint8_t* payload) {
            handle_control(header, payload);
        });
    if (!ok) s_state->events.error(tab5::Channel::Control, tab5::ErrorCode::Malformed, bad_seq);
}

tab5::ErrorCode error_code(error_t err) {
    switch (err) {
        case ERROR_INVALID_ARGUMENT: return tab5::ErrorCode::OutOfBounds;
        case ERROR_NOT_SUPPORTED: return tab5::ErrorCode::Unsupported;
        default: return tab5::ErrorCode::DecodeFailed;
    }
}

void handle_video(const tab5::MsgHeader& header, const uint8_t* payload, uint32_t session) {
    auto fail = [&](tab5::ErrorCode code) {
        s_state->events.error(tab5::Channel::Video, code, header.seq);
    };
    auto fail_error = [&](error_t err) {
        if (err != ERROR_NONE) fail(error_code(err));
    };
    std::lock_guard<std::mutex> panel_lock(s_state->panel_mutex);
    if (s_state->session.load() != session) return;
    if (s_state->overlay_visible.load()) {
        // The full-screen menu covers the stream: draws are clipped away and swaps complete at once.
        if (static_cast<tab5::Type>(header.type) == tab5::Type::Swap) {
            s_state->swaps++;
            s_state->stats_swaps++;
            const tab5::SwapDoneEvent event = {static_cast<uint32_t>(esp_timer_get_time())};
            s_state->events.send(tab5::Type::SwapDone, header.seq, &event, sizeof(event));
        }
        return;
    }
    switch (static_cast<tab5::Type>(header.type)) {
        case tab5::Type::DrawDirect: {
            tab5::DrawDirect draw = {};
            if (header.length < sizeof(draw)) return fail(tab5::ErrorCode::Malformed);
            memcpy(&draw, payload, sizeof(draw));
            if (draw.target > 1 || draw.y % kDirectAlign || draw.height % kDirectAlign) {
                return fail(tab5::ErrorCode::Malformed);
            }
            if (draw.height == 0 || draw.y + draw.height > kPanelHeight) {
                return fail(tab5::ErrorCode::OutOfBounds);
            }
            const uint8_t* data = payload + sizeof(draw);
            const uint32_t bytes = header.length - sizeof(draw);
            const auto buffer = static_cast<StreamPanel::Buffer>(draw.target);
            switch (static_cast<tab5::Encoding>(draw.encoding)) {
                case tab5::Encoding::Jpeg:
                    fail_error(s_state->panel.decode_rows(buffer, draw.y, draw.height, data, bytes));
                    return;
                case tab5::Encoding::Raw:
                    if (header.epoch != 1) return;
                    fail_error(s_state->panel.write_rows(buffer, draw.y, draw.height, data, bytes));
                    return;
                case tab5::Encoding::Lz4:
                    if (header.epoch != 1) return;
                    fail_error(s_state->panel.write_lz4_rows(buffer, draw.y, draw.height, data, bytes));
                    return;
                default:
                    return fail(tab5::ErrorCode::Unsupported);
            }
        }
        case tab5::Type::DrawBlit: {
            tab5::DrawBlit draw = {};
            if (header.length < sizeof(draw)) return fail(tab5::ErrorCode::Malformed);
            memcpy(&draw, payload, sizeof(draw));
            if (draw.target > 1 || draw.rotation > 3 || draw.src_w == 0 || draw.src_h == 0 ||
                draw.dst_w == 0 || draw.dst_h == 0) {
                return fail(tab5::ErrorCode::Malformed);
            }
            if (draw.src_w > kBlitMaxSize || draw.src_h > kBlitMaxSize) {
                return fail(tab5::ErrorCode::TooLarge);
            }
            if (draw.dst_x + draw.dst_w > kPanelWidth || draw.dst_y + draw.dst_h > kPanelHeight) {
                return fail(tab5::ErrorCode::OutOfBounds);
            }
            const uint8_t* data = payload + sizeof(draw);
            const uint32_t bytes = header.length - sizeof(draw);
            fail_error(s_state->panel.blit(static_cast<StreamPanel::Buffer>(draw.target), draw, data, bytes));
            return;
        }
        case tab5::Type::Fill: {
            tab5::Fill fill = {};
            if (header.length != sizeof(fill)) return fail(tab5::ErrorCode::Malformed);
            memcpy(&fill, payload, sizeof(fill));
            if (fill.target > 1) return fail(tab5::ErrorCode::Malformed);
            fail_error(s_state->panel.fill(static_cast<StreamPanel::Buffer>(fill.target),
                                           fill.x, fill.y, fill.w, fill.h, fill.color));
            return;
        }
        case tab5::Type::Swap: {
            fail_error(s_state->panel.swap());
            s_state->swaps++;
            s_state->stats_swaps++;
            const tab5::SwapDoneEvent event = {static_cast<uint32_t>(esp_timer_get_time())};
            s_state->events.send(tab5::Type::SwapDone, header.seq, &event, sizeof(event));
            return;
        }
        case tab5::Type::Clear: {
            if (header.length != sizeof(uint32_t)) return fail(tab5::ErrorCode::Malformed);
            s_state->panel.clear();
            return;
        }
        case tab5::Type::DisplayPower: {
            tab5::ByteEvent power = {};
            if (header.length != sizeof(power)) return fail(tab5::ErrorCode::Malformed);
            memcpy(&power, payload, sizeof(power));
            s_state->host_display_on = power.value != 0;
            s_state->panel.set_power(power.value != 0);
            if (power.value == 0) s_state->panel.clear();
            return;
        }
        default:
            fail(tab5::ErrorCode::Malformed);
            return;
    }
}

void video_received(const uint8_t* data, uint32_t length, uint32_t session) {
    s_state->last_rx_us = esp_timer_get_time();
    uint32_t bad_seq = 0;
    const bool ok = tab5::for_each_message(
        data, length, &bad_seq,
        [session](const tab5::MsgHeader& header, const uint8_t* payload) {
            handle_video(header, payload, session);
        });
    if (!ok) s_state->events.error(tab5::Channel::Video, tab5::ErrorCode::Malformed, bad_seq);
    update_stats(length);
}

void audio_received(const AudioJob& job, uint32_t* audio_session, bool* have_format,
                    tab5::AudioFormat* format) {
    s_state->last_rx_us = esp_timer_get_time();
    if (job.session != *audio_session) {
        *audio_session = job.session;
        *have_format = false;
    }
    uint32_t bad_seq = 0;
    const bool ok = tab5::for_each_message(
        job.data, job.length, &bad_seq,
        [have_format, format](const tab5::MsgHeader& header, const uint8_t* payload) {
            switch (static_cast<tab5::Type>(header.type)) {
                case tab5::Type::AudioFormat: {
                    tab5::AudioFormat next = {};
                    if (header.length != sizeof(next)) {
                        s_state->events.error(tab5::Channel::Audio, tab5::ErrorCode::Malformed, header.seq);
                        *have_format = false;
                        return;
                    }
                    memcpy(&next, payload, sizeof(next));
                    const bool valid = next.sample_rate != 0 && next.sample_rate <= 44100 &&
                                       (next.channels == 1 || next.channels == 2) &&
                                       (next.bits == 16 || next.bits == 24 || next.bits == 32) &&
                                       next.clock <= static_cast<uint8_t>(tab5::AudioClock::Host);
                    if (!valid) {
                        s_state->events.error(tab5::Channel::Audio, tab5::ErrorCode::Unsupported, header.seq);
                        *have_format = false;
                        return;
                    }
                    *format = next;
                    *have_format = true;
                    return;
                }
                case tab5::Type::AudioData: {
                    if (!*have_format) return;
                    const uint32_t frame_bytes = format->channels * format->bits / 8;
                    if (header.length % frame_bytes != 0) {
                        s_state->events.error(tab5::Channel::Audio, tab5::ErrorCode::Malformed, header.seq);
                        return;
                    }
                    s_state->audio_out.write_bulk(format->sample_rate, format->bits, format->channels,
                                              payload, header.length);
                    const tab5::AudioEvent event = {
                        static_cast<uint32_t>(esp_timer_get_time()), 0,
                        format->sample_rate / 20 * format->channels};
                    s_state->events.send(tab5::Type::Audio, 0, &event, sizeof(event));
                    return;
                }
                default:
                    s_state->events.error(tab5::Channel::Audio, tab5::ErrorCode::Malformed, header.seq);
                    return;
            }
        });
    if (!ok) s_state->events.error(tab5::Channel::Audio, tab5::ErrorCode::Malformed, bad_seq);
    update_stats(job.length);
}

// Caller has already claimed the slot for USB.
void submit_slot(Slot* slot) {
    if (s_state == nullptr || !s_state->running) {
        slot->owner.store(SlotOwner::Idle);
        return;
    }
    Receiver& receiver = *slot->receiver;
    if (!receiver.active || !receiver.vendor) {
        slot->owner.store(SlotOwner::Idle);
        return;
    }
    const esp_err_t err = receiver.vendor->out().submit(&slot->transfer);
    if (err != ESP_OK) {
        slot->owner.store(SlotOwner::Idle);
        ESP_LOGW(TAG, "submit channel %u: %s", static_cast<unsigned>(receiver.channel), esp_err_to_name(err));
    }
}

void try_submit_idle(Slot* slot) {
    SlotOwner expected = SlotOwner::Idle;
    if (!slot->owner.compare_exchange_strong(expected, SlotOwner::Usb)) return;
    submit_slot(slot);
}

void finish_worker_slot(Slot* slot) {
    SlotOwner expected = SlotOwner::Worker;
    if (!slot->owner.compare_exchange_strong(expected, SlotOwner::Idle)) return;
    if (s_state != nullptr && s_state->running) try_submit_idle(slot);
}

void touch_task_main(void* arg) {
    (void)arg;
    enum class Gesture : uint8_t { None, Corner, Input, Swiped, Menu };
    constexpr int kCornerSize = 96;
    constexpr int kSwipeDistance = 48;
    constexpr int kTapSlop = 24;
    Gesture gesture = Gesture::None;
    int start_lx = 0, start_ly = 0;
    int menu_pressed = 0;
    int three_finger_frames = 0;
    bool event_suppressed = false;
    int64_t next_keyboard_check_us = 0;
    while (s_state->running) {
        retry_mouse_report();
        const int64_t check_now_us = esp_timer_get_time();
        if (s_state->mode == SCREENSTREAMER_MODE_PC_APP && check_now_us >= next_keyboard_check_us) {
            next_keyboard_check_us = check_now_us + 500 * 1000;
            Device* keyboard = nullptr;
            const bool present =
                device_get_first_active_by_type(&KEYBOARD_TYPE, &keyboard) == ERROR_NONE &&
                keyboard != nullptr;
            if (keyboard != nullptr) device_put(keyboard);
            if (s_state->keyboard_option && present != s_state->keyboard_enabled &&
                !s_state->restart_requested.load()) {
                ESP_LOGI(TAG, "keyboard %s, requesting USB restart", present ? "attached" : "detached");
                s_state->restart_requested = true;
            }
        }
        uint16_t xs[kMaxTouchPoints] = {};
        uint16_t ys[kMaxTouchPoints] = {};
        uint8_t count = 0;
        const error_t read_error = touch_read_data(s_state->touch, pdMS_TO_TICKS(10));
        if (!s_state->running) break;
        if (read_error == ERROR_NONE) {
            if (!touch_get_touched_points(s_state->touch, xs, ys, nullptr, &count, kMaxTouchPoints)) {
                count = 0;
            }
        } else {
            count = 0;
        }
        if (count > kMaxTouchPoints) count = kMaxTouchPoints;
        // Three fingers held for a moment exits. Two fingers belong to the trackpad
        // (right-click and scroll), so they must not close the app.
        if (count >= 3) {
            three_finger_frames++;
            if (three_finger_frames >= 30) s_state->exit_requested = true;
        } else {
            three_finger_frames = 0;
        }

        tab5::TouchPoint points[kMaxTouchPoints] = {};
        uint16_t lxs[kMaxTouchPoints] = {};
        uint16_t lys[kMaxTouchPoints] = {};
        for (int i = 0; i < count; i++) {
            points[i] = {static_cast<uint8_t>(i), 0, xs[i], ys[i], 0};
            if (kOrientation == 1) {
                lxs[i] = static_cast<uint16_t>(kPanelHeight - 1 - ys[i]);
                lys[i] = xs[i];
            } else {
                lxs[i] = xs[i];
                lys[i] = ys[i];
            }
        }
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(s_state->touch_mutex);
            changed = count != s_state->last_touch_count;
            if (!changed && count > 0) {
                changed = memcmp(points, s_state->last_touch_points,
                                 static_cast<size_t>(count) * sizeof(tab5::TouchPoint)) != 0;
            }
            if (changed) {
                s_state->last_touch_count = count;
                memset(s_state->last_touch_points, 0, sizeof(s_state->last_touch_points));
                if (count > 0) {
                    memcpy(s_state->last_touch_points, points,
                           static_cast<size_t>(count) * sizeof(tab5::TouchPoint));
                }
            }
        }
        const int64_t now_us = esp_timer_get_time();
        const auto mode = static_cast<tab5::InputMode>(s_state->touch_mode.load());
        auto feed = [&](const uint16_t* fx, const uint16_t* fy, int n) {
            if (s_state->mode != SCREENSTREAMER_MODE_PC_APP) {
                event_suppressed = false;
                return;
            }
            const auto current = static_cast<tab5::InputMode>(s_state->touch_mode.load());
            if (current == tab5::InputMode::Event && s_state->session.load() != 0) {
                // Windows touch already provides tap-and-hold right click and one-finger
                // scrolling. Injecting a second contact makes Windows/Stardock see two left
                // clicks, so multi-finger touches are suppressed until all fingers lift.
                if (n > 1) {
                    if (!event_suppressed) {
                        send_touch_event(nullptr, 0);
                        event_suppressed = true;
                    }
                    return;
                }
                if (n == 0) {
                    if (!event_suppressed) send_touch_event(nullptr, 0);
                    event_suppressed = false;
                    return;
                }
                if (event_suppressed) return;
                tab5::TouchPoint native[kMaxTouchPoints] = {};
                for (int i = 0; i < n; i++) {
                    native[i] = {static_cast<uint8_t>(i), 0,
                                 static_cast<uint16_t>(fy[i]),
                                 static_cast<uint16_t>(kPanelHeight - 1 - fx[i]), 0};
                }
                send_touch_event(native, n);
            } else if (current == tab5::InputMode::Hid) {
                event_suppressed = false;
                s_state->trackpad.touch(fx, fy, n, now_us);
            } else {
                event_suppressed = false;
            }
        };

        if (!s_state->overlay_visible.load() &&
            (gesture == Gesture::Menu || gesture == Gesture::Swiped)) {
            gesture = Gesture::None;
            menu_pressed = 0;
        }

        if (s_state->overlay_visible.load()) {
            if (gesture == Gesture::Swiped) {
                // The swipe that opened the menu must be released before buttons react.
                if (count == 0) gesture = Gesture::None;
                s_state->trackpad.tick(now_us);
                continue;
            }
            if (gesture != Gesture::Menu) {
                gesture = Gesture::Menu;
                menu_pressed = 0;
            }
            if (changed) {
                if (count == 0) {
                    const int button = menu_pressed;
                    menu_pressed = 0;
                    gesture = Gesture::None;
                    if (button == 1) {
                        close_overlay();
                    } else if (button == 2) {
                        s_state->exit_requested = true;
                    } else {
                        redraw_overlay(0);
                    }
                } else {
                    const int button = StreamPanel::overlay_button_at(lxs[0], lys[0]);
                    if (button != menu_pressed) {
                        menu_pressed = button;
                        redraw_overlay(button);
                    }
                }
            }
            s_state->trackpad.tick(now_us);
            continue;
        }

        if (changed) {
            if (count == 0) {
                if (gesture == Gesture::Corner) {
                    uint16_t sx = static_cast<uint16_t>(start_lx);
                    uint16_t sy = static_cast<uint16_t>(start_ly);
                    feed(&sx, &sy, 1);
                    feed(nullptr, nullptr, 0);
                } else if (gesture == Gesture::Input) {
                    feed(nullptr, nullptr, 0);
                }
                gesture = Gesture::None;
            } else {
                if (gesture == Gesture::None) {
                    start_lx = lxs[0];
                    start_ly = lys[0];
                    const bool in_corner = count == 1 &&
                        start_lx >= kLogicalWidth - kCornerSize &&
                        start_ly >= kLogicalHeight - kCornerSize;
                    gesture = in_corner ? Gesture::Corner : Gesture::Input;
                }
                if (gesture == Gesture::Corner) {
                    const int left = start_lx - lxs[0];
                    const int up = start_ly - lys[0];
                    if (count != 1 || left < -kTapSlop || up < -kTapSlop) {
                        gesture = Gesture::Input;
                        uint16_t sx = static_cast<uint16_t>(start_lx);
                        uint16_t sy = static_cast<uint16_t>(start_ly);
                        feed(&sx, &sy, 1);
                        feed(lxs, lys, count);
                    } else if (left >= kSwipeDistance || up >= kSwipeDistance) {
                        gesture = Gesture::Swiped;
                        open_overlay();
                    }
                } else if (gesture == Gesture::Input) {
                    feed(lxs, lys, count);
                }
            }
        }
        s_state->trackpad.tick(now_us);
    }
    xSemaphoreGive(s_state->touch_exited);
    vTaskDelete(nullptr);
}

void keyboard_task_main(void* arg) {
    (void)arg;
    while (s_state->running) {
        retry_key_state();
        if (s_state->keyboard_device != nullptr) {
            for (int burst = 0; burst < 32; burst++) {
                KeyboardKeyData data = {};
                const error_t err = keyboard_read_key(s_state->keyboard_device, &data);
                if (err != ERROR_NONE) break;
                if (data.hid_keycode != 0) {
                    handle_key_event(data.hid_modifier, data.hid_keycode, data.pressed);
                } else if (data.key == 0) {
                    break;
                }
                if (!data.continue_reading) break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    xSemaphoreGive(s_state->keyboard_exited);
    vTaskDelete(nullptr);
}

void video_task_main(void* arg) {
    (void)arg;
    for (;;) {
        VideoJob job = {};
        if (xQueueReceive(s_state->video_queue, &job, portMAX_DELAY) != pdTRUE) continue;
        if (job.slot == nullptr) break;
        if (s_state->running && job.session == s_state->session.load()) {
            video_received(job.data, job.length, job.session);
        }
        finish_worker_slot(job.slot);
    }
    xSemaphoreGive(s_state->video_exited);
    vTaskDelete(nullptr);
}

void audio_task_main(void* arg) {
    (void)arg;
    uint32_t audio_session = 0;
    bool have_format = false;
    tab5::AudioFormat format = {};
    constexpr int64_t kSessionTimeoutUs = 3 * 1000 * 1000;
    for (;;) {
        AudioJob job = {};
        const bool got = xQueueReceive(s_state->audio_queue, &job, pdMS_TO_TICKS(5)) == pdTRUE;
        s_state->audio_out.update();
        if (got) {
            if (job.slot == nullptr) break;
            if (s_state->running && job.session == s_state->session.load()) {
                audio_received(job, &audio_session, &have_format, &format);
            }
            finish_worker_slot(job.slot);
        }
        if (s_state->waiting_redraw.exchange(false) && s_state->session.load() == 0) {
            std::lock_guard<std::mutex> panel_lock(s_state->panel_mutex);
            s_state->panel.set_power(true);
            s_state->panel.show_waiting(s_state->configured.load() && !s_state->suspended.load());
        }
        const int64_t now = esp_timer_get_time();
        if (s_state->session.load() != 0 && now - s_state->last_rx_us.load() > kSessionTimeoutUs) {
            bool timed_out = false;
            {
                std::lock_guard<std::mutex> lock(s_state->session_mutex);
                if (s_state->session.load() != 0 &&
                    esp_timer_get_time() - s_state->last_rx_us.load() > kSessionTimeoutUs) {
                    end_session_locked();
                    timed_out = true;
                }
            }
            if (timed_out) {
                ESP_LOGW(TAG, "session timed out");
                s_state->events.send(tab5::Type::Closed, 0, nullptr, 0);
            }
        }
        s_state->audio_out.update();
        s_state->audio_out.drain_uac();
    }
    xSemaphoreGive(s_state->audio_exited);
    vTaskDelete(nullptr);
}

void slot_done(usb_device::Transfer* transfer) {
    auto* slot = static_cast<Slot*>(transfer->context);
    Receiver& receiver = *slot->receiver;
    SlotOwner expected = SlotOwner::Usb;
    if (!slot->owner.compare_exchange_strong(expected, SlotOwner::Idle)) return;
    if (transfer->status == usb_device::TransferStatus::Canceled) return;
    if (transfer->status == usb_device::TransferStatus::Completed) {
        if (receiver.channel == tab5::Channel::Video) {
            const uint32_t session = s_state != nullptr ? s_state->session.load() : 0;
            if (s_state != nullptr && s_state->running && session != 0 &&
                s_state->video_queue != nullptr) {
                SlotOwner idle = SlotOwner::Idle;
                if (slot->owner.compare_exchange_strong(idle, SlotOwner::Worker)) {
                    VideoJob job = {slot, transfer->buffer, transfer->actual, session};
                    if (xQueueSend(s_state->video_queue, &job, 0) == pdTRUE) return;
                    SlotOwner worker = SlotOwner::Worker;
                    slot->owner.compare_exchange_strong(worker, SlotOwner::Idle);
                }
            }
            try_submit_idle(slot);
            return;
        }
        if (receiver.channel == tab5::Channel::Audio) {
            const uint32_t session = s_state != nullptr ? s_state->session.load() : 0;
            if (s_state != nullptr && s_state->running && session != 0 &&
                s_state->audio_queue != nullptr && s_state->audio_task != nullptr) {
                SlotOwner idle = SlotOwner::Idle;
                if (slot->owner.compare_exchange_strong(idle, SlotOwner::Worker)) {
                    AudioJob job = {slot, transfer->buffer, transfer->actual, session};
                    if (xQueueSend(s_state->audio_queue, &job, 0) == pdTRUE) return;
                    SlotOwner worker = SlotOwner::Worker;
                    slot->owner.compare_exchange_strong(worker, SlotOwner::Idle);
                }
            }
            try_submit_idle(slot);
            return;
        }
    } else {
        ESP_LOGW(TAG, "channel %u status %d", static_cast<unsigned>(receiver.channel), static_cast<int>(transfer->status));
    }
    try_submit_idle(slot);
}

esp_err_t init_receiver(Receiver& receiver, tab5::Channel channel, const char* name, const char* guid, uint32_t slot_bytes, uint32_t caps, int slot_count) {
    receiver.channel = channel;
    receiver.slot_bytes = slot_bytes;
    receiver.caps = caps;
    receiver.slot_count = slot_count;
    for (int i = 0; i < slot_count; i++) {
        Slot& slot = receiver.slots[i];
        slot.receiver = &receiver;
        slot.transfer.buffer = static_cast<uint8_t*>(heap_caps_aligned_alloc(kBufferAlignment, slot_bytes, caps));
        if (!slot.transfer.buffer) return ESP_ERR_NO_MEM;
        slot.transfer.length = slot_bytes;
        slot.transfer.callback = slot_done;
        slot.transfer.context = &slot;
    }
    usb_device::Vendor::Config config;
    config.name = name;
    config.in = false;
    config.out = true;
    config.winusb = true;
    config.device_interface_guid = guid;
    config.configured = [&receiver] {
        receiver.active = true;
        for (int i = 0; i < receiver.slot_count; i++) {
            try_submit_idle(&receiver.slots[i]);
        }
    };
    config.unconfigured = [&receiver] {
        receiver.active = false;
    };
    receiver.vendor = std::make_shared<usb_device::Vendor>(std::move(config));
    return ESP_OK;
}

void free_receiver(Receiver& receiver) {
    for (int i = 0; i < receiver.slot_count; i++) {
        heap_caps_free(receiver.slots[i].transfer.buffer);
        receiver.slots[i].transfer.buffer = nullptr;
    }
    receiver.vendor.reset();
    receiver.slot_count = 0;
}

void control_done(usb_device::Transfer* transfer) {
    if (transfer->status == usb_device::TransferStatus::Canceled) return;
    if (transfer->status == usb_device::TransferStatus::Completed) {
        control_received(transfer->buffer, transfer->actual);
    } else {
        ESP_LOGW(TAG, "control status %d", static_cast<int>(transfer->status));
    }
    if (s_state->control && s_state->configured) {
        const esp_err_t err = s_state->control->out().submit(transfer);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "resubmit control: %s", esp_err_to_name(err));
        }
    }
}

std::string serial_number() {
    uint8_t mac[6] = {};
    char text[13] = {};
    if (esp_read_mac(mac, ESP_MAC_BASE) != ESP_OK) return std::string("000000000000");
    snprintf(text, sizeof(text), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return std::string(text);
}

Device* find_device(const char* name) {
    Device* device = nullptr;
    if (device_get_by_name(name, &device) != ERROR_NONE) return nullptr;
    return device;
}

Device* find_power_output_device() {
    Device* found = nullptr;
    device_for_each_of_type(&POWER_SUPPLY_TYPE, &found, [](Device* device, void* context) -> bool {
        auto** result = static_cast<Device**>(context);
        if (*result != nullptr) return false;
        if (!power_supply_supports_power_output(device)) return true;
        if (device_get(device) == ERROR_NONE) {
            *result = device;
            return false;
        }
        return true;
    });
    return found;
}

// Tab5's USB-A 5V boost powers the USB-A host port. While the port is a USB device, leaving it
// on back-feeds 5V into the host port and can trip the host's overcurrent protection. The board
// exposes it through the power supply API; save the user's choice and restore it afterwards.
void release_usb_host() {
    // Stop the host while the port is still powered, then switch off VBUS. Cutting VBUS while
    // the host is enumerating a device can trip an assert in the USB host library.
    Device* host = find_device("usbhost0");
    if (host) {
        // Unregister first: otherwise the kernel hotplug poller sees the stopped host and
        // restarts it while our USB device mode owns the PHY.
        device_hotplug_unregister(host);
        const error_t err = device_stop(host);
        if (err != ERROR_NONE) ESP_LOGW(TAG, "stop usbhost0: %s", error_to_string(err));
        device_put(host);
    }
    Device* power_output = find_power_output_device();
    if (power_output != nullptr) {
        s_state->usb_a_5v_restore = power_supply_is_power_output_enabled(power_output);
        const error_t err = power_supply_set_power_output_enabled(power_output, false);
        if (err == ERROR_NONE) {
            s_state->usb_a_5v_changed = true;
            ESP_LOGI(TAG, "USB-A 5V off");
        } else {
            ESP_LOGW(TAG, "USB-A 5V off: %s", error_to_string(err));
        }
        device_put(power_output);
    } else {
        ESP_LOGW(TAG, "power output control unavailable");
    }
}

void restore_usb_host(bool restore_power_output, bool power_output_enabled) {
    if (restore_power_output) {
        Device* power_output = find_power_output_device();
        if (power_output != nullptr) {
            const error_t err = power_supply_set_power_output_enabled(power_output, power_output_enabled);
            if (err == ERROR_NONE) {
                ESP_LOGI(TAG, "USB-A 5V %s", power_output_enabled ? "on" : "off");
            } else {
                ESP_LOGW(TAG, "USB-A 5V %s: %s", power_output_enabled ? "on" : "off", error_to_string(err));
            }
            device_put(power_output);
        }
    }
    Device* host = find_device("usbhost0");
    if (host) {
        const error_t err = device_start(host);
        if (err != ERROR_NONE) ESP_LOGW(TAG, "start usbhost0: %s", error_to_string(err));
        else device_hotplug_register(host);
        device_put(host);
    }
}

void cleanup_state(State* state, bool restore_host) {
    if (state == nullptr) return;
    state->running = false;
    // Stop the USB device first: Device::stop() runs unconfigured() and cancels
    // queued transfers, invoking the monitor and receiver callbacks on its task.
    // Those callbacks reference the panel, queues and monitor objects below, so
    // none of them may be torn down until the device is completely stopped.
    state->device.reset();
    if (state->video_exited != nullptr) {
        vSemaphoreDelete(state->video_exited);
        state->video_exited = nullptr;
    }
    if (state->video_queue != nullptr) {
        vQueueDelete(state->video_queue);
        state->video_queue = nullptr;
    }
    if (state->audio_exited != nullptr) {
        vSemaphoreDelete(state->audio_exited);
        state->audio_exited = nullptr;
    }
    if (state->audio_queue != nullptr) {
        vQueueDelete(state->audio_queue);
        state->audio_queue = nullptr;
    }
    if (state->touch_exited != nullptr) {
        vSemaphoreDelete(state->touch_exited);
        state->touch_exited = nullptr;
    }
    if (state->touch != nullptr) {
        device_put(state->touch);
        state->touch = nullptr;
    }
    if (state->keyboard_exited != nullptr) {
        vSemaphoreDelete(state->keyboard_exited);
        state->keyboard_exited = nullptr;
    }
    if (state->keyboard_device != nullptr) {
        device_put(state->keyboard_device);
        state->keyboard_device = nullptr;
    }
    free_receiver(state->video);
    free_receiver(state->audio);
    heap_caps_free(state->control_buffer);
    state->control_buffer = nullptr;
    state->control.reset();
    state->monitor.reset();
    state->speaker.reset();
    state->mouse.reset();
    state->keyboard.reset();
    state->audio_out.release();
    const bool restore_power_output = state->usb_a_5v_changed;
    const bool power_output_enabled = state->usb_a_5v_restore;
    delete state; // StreamPanel releases the display
    if (restore_host) restore_usb_host(restore_power_output, power_output_enabled);
}

} // namespace

error_t start(ScreenStreamerMode mode, uint32_t options) {
    if (s_state != nullptr) return ERROR_NONE;
    if (mode != SCREENSTREAMER_MODE_PC_APP && mode != SCREENSTREAMER_MODE_DISPLAYLINK &&
        mode != SCREENSTREAMER_MODE_GUD) {
        return ERROR_INVALID_ARGUMENT;
    }
    options &= SCREENSTREAMER_OPTION_ALL;
    s_state = new State();
    if (s_state == nullptr) return ERROR_OUT_OF_MEMORY;
    s_state->mode = mode;
    s_state->options = options;
    s_state->usb_audio = (options & SCREENSTREAMER_OPTION_USB_AUDIO) != 0;
    s_state->keyboard_option = (options & SCREENSTREAMER_OPTION_KEYBOARD_INPUT) != 0;
    if (s_state->events.init() != ESP_OK) {
        delete s_state;
        s_state = nullptr;
        return ERROR_OUT_OF_MEMORY;
    }
    const error_t panel_error = s_state->panel.acquire();
    if (panel_error != ERROR_NONE) {
        ESP_LOGE(TAG, "panel acquire failed: %s", error_to_string(panel_error));
        delete s_state;
        s_state = nullptr;
        return panel_error;
    }
    bool pc_app = mode == SCREENSTREAMER_MODE_PC_APP;
    if (pc_app) {
        const error_t audio_error = s_state->audio_out.acquire();
        if (audio_error != ERROR_NONE) {
            ESP_LOGW(TAG, "audio output unavailable: %s", error_to_string(audio_error));
        }
        std::lock_guard<std::mutex> panel_lock(s_state->panel_mutex);
        s_state->panel.show_waiting(false);
    } else {
        const error_t monitor_error = s_state->panel.monitor_begin();
        if (monitor_error != ERROR_NONE) {
            ESP_LOGE(TAG, "monitor canvas: %s", error_to_string(monitor_error));
            delete s_state;
            s_state = nullptr;
            return monitor_error;
        }
        std::lock_guard<std::mutex> panel_lock(s_state->panel_mutex);
        s_state->panel.monitor_show_waiting(false);
        s_state->panel.monitor_present();
    }
    s_state->touch_present =
        device_get_first_active_by_type(&TOUCH_TYPE, &s_state->touch) == ERROR_NONE &&
        s_state->touch != nullptr;
    s_state->touch_enabled = pc_app && s_state->touch_present &&
                             (options & SCREENSTREAMER_OPTION_TOUCH_INPUT) != 0;
    if (pc_app) {
        const bool keyboard_present =
            device_get_first_active_by_type(&KEYBOARD_TYPE, &s_state->keyboard_device) == ERROR_NONE &&
            s_state->keyboard_device != nullptr;
        s_state->keyboard_enabled = keyboard_present && s_state->keyboard_option;
    }
    if (pc_app) {
        s_state->video_queue = xQueueCreate(4, sizeof(VideoJob));
        s_state->video_exited = xSemaphoreCreateBinary();
        s_state->audio_queue = xQueueCreate(4, sizeof(AudioJob));
        s_state->audio_exited = xSemaphoreCreateBinary();
        s_state->touch_exited = xSemaphoreCreateBinary();
        s_state->keyboard_exited = xSemaphoreCreateBinary();
        if (s_state->video_queue == nullptr || s_state->video_exited == nullptr ||
            s_state->audio_queue == nullptr || s_state->audio_exited == nullptr ||
            s_state->touch_exited == nullptr || s_state->keyboard_exited == nullptr) {
            cleanup_state(s_state, false);
            s_state = nullptr;
            return ERROR_OUT_OF_MEMORY;
        }
    } else {
        s_state->touch_exited = xSemaphoreCreateBinary();
        if (s_state->touch_exited == nullptr) {
            cleanup_state(s_state, false);
            s_state = nullptr;
            return ERROR_OUT_OF_MEMORY;
        }
    }

    s_state->configured = false;
    s_state->suspended = false;
    s_state->restart_requested = false;
    s_state->session = 0;
    s_state->sessions = 0;
    s_state->swaps = 0;
    s_state->bytes = 0;
    s_state->last_rx_us = 0;
    s_state->stats_start_us = 0;
    s_state->stats_bytes = 0;
    s_state->stats_swaps = 0;
    s_state->monitor_active = false;
    s_state->touch_mode = pc_app && s_state->touch_enabled
                              ? static_cast<uint8_t>(tab5::InputMode::Hid)
                              : static_cast<uint8_t>(tab5::InputMode::None);
    s_state->keyboard_mode = pc_app && s_state->keyboard_enabled
                                 ? static_cast<uint8_t>(tab5::InputMode::Hid)
                                 : static_cast<uint8_t>(tab5::InputMode::None);
    s_state->trackpad.set_sender(send_mouse_report);
    s_state->trackpad.set_active(pc_app && s_state->touch_enabled);
    s_state->running = true;
    release_usb_host();

    usb_device::DeviceConfig config;
    config.port = usb_device::Port::HighSpeed;
    config.task_priority = 9;
    config.task_core = 1;
    config.info.manufacturer = "M5Stack";
    config.info.product = "Tactility Screen Streamer";
    config.info.serial = serial_number();

    if (pc_app) {
        config.info.vendor_id = 0xf055;
        config.info.product_id = 0x1118;
        // Windows caches MS OS 2.0 descriptors per bcdDevice, so distinguish each interface layout.
        config.info.bcd_device = static_cast<uint16_t>(
            0x0300 | (s_state->usb_audio ? 0x01 : 0) |
            (s_state->keyboard_enabled ? 0x02 : 0) | (s_state->touch_enabled ? 0x04 : 0));
        config.info.ms_os_20 = true;
    } else {
        config.info.vendor_id = mode == SCREENSTREAMER_MODE_DISPLAYLINK
                                    ? displaylink::kVendorId
                                    : gud::kVendorId;
        config.info.product_id = mode == SCREENSTREAMER_MODE_DISPLAYLINK
                                     ? displaylink::kProductId
                                     : gud::kProductId;
        config.info.bcd_device = 0x0100;
        config.info.ms_os_20 = false;
    }
    s_state->device = std::make_unique<usb_device::Device>(config);

    esp_err_t err = ESP_OK;
    if (pc_app) {
        usb_device::Vendor::Config control;
        control.name = "Tab5 Control";
        control.in = true;
        control.out = true;
        control.winusb = true;
        control.device_interface_guid = kControlGuid;
        control.configured = [] {
            s_state->configured = true;
            s_state->waiting_redraw = true;
            s_state->events.start(s_state->control->in());
            if (s_state->control_buffer) {
                s_state->control_transfer.buffer = s_state->control_buffer;
                s_state->control_transfer.length = kControlBytes;
                s_state->control_transfer.callback = control_done;
                s_state->control_transfer.context = nullptr;
                const esp_err_t err = s_state->control->out().submit(&s_state->control_transfer);
                if (err != ESP_OK) ESP_LOGW(TAG, "submit control: %s", esp_err_to_name(err));
            }
        };
        control.unconfigured = [] {
            s_state->configured = false;
            s_state->events.stop();
            end_session();
            s_state->waiting_redraw = true;
        };
        control.suspended = [] { s_state->suspended = true; end_session(); };
        control.resumed = [] { s_state->suspended = false; };
        s_state->control = std::make_shared<usb_device::Vendor>(std::move(control));

        s_state->control_buffer = static_cast<uint8_t*>(heap_caps_aligned_alloc(kBufferAlignment, kControlBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        if (!s_state->control_buffer) {
            ESP_LOGE(TAG, "no memory for control buffer");
            cleanup_state(s_state, true);
            s_state = nullptr;
            return ERROR_OUT_OF_MEMORY;
        }

        err = init_receiver(s_state->video, tab5::Channel::Video, "Tab5 Video", kVideoGuid, kVideoBytes, MALLOC_CAP_SPIRAM, kVideoSlots);
        if (err == ESP_OK) {
            err = init_receiver(s_state->audio, tab5::Channel::Audio, "Tab5 Audio", kAudioGuid, kAudioBytes, MALLOC_CAP_SPIRAM, kAudioSlots);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "receiver init: %s", esp_err_to_name(err));
            cleanup_state(s_state, true);
            s_state = nullptr;
            return ERROR_OUT_OF_MEMORY;
        }

        if (s_state->usb_audio) {
            usb_device::UacSpeaker::Config speaker_config;
            speaker_config.name = "Tab5 Speaker";
            speaker_config.sync = usb_device::UacSpeaker::Sync::Async;
            speaker_config.formats = {{2, 16}};
            speaker_config.sample_rates = {44100};
            speaker_config.volume_min = -40 * 256;
            speaker_config.volume_max = 0;
            speaker_config.volume_resolution = 128;
            speaker_config.volume = s_state->audio_out.uac_volume().volume;
            speaker_config.started = [](const usb_device::UacSpeaker::Format&, uint32_t) {
                if (s_state != nullptr) s_state->audio_out.uac_started();
            };
            speaker_config.stopped = [] {
                if (s_state != nullptr) s_state->audio_out.uac_stopped();
            };
            speaker_config.received = [](const uint8_t* pcm, size_t bytes) {
                if (s_state != nullptr) s_state->audio_out.uac_received(pcm, bytes);
            };
            speaker_config.volume_changed = [](bool mute, int16_t volume) {
                if (s_state == nullptr) return;
                s_state->audio_out.set_uac_volume(mute, volume);
                const tab5::VolumeMessage message = {
                    static_cast<uint8_t>(tab5::Stream::Uac), static_cast<uint8_t>(mute), volume};
                s_state->events.send(tab5::Type::Volume, 0, &message, sizeof(message));
            };
            s_state->speaker = std::make_shared<usb_device::UacSpeaker>(std::move(speaker_config));
        }

        if (s_state->touch_enabled) {
            usb_device::Hid::Config mouse_config;
            mouse_config.name = "Tab5 Trackpad";
            mouse_config.boot = usb_device::Hid::Boot::Mouse;
            s_state->mouse = std::make_shared<usb_device::Hid>(std::move(mouse_config));
        }
        if (s_state->keyboard_enabled) {
            usb_device::Hid::Config keyboard_config;
            keyboard_config.name = "Tab5 Keyboard";
            keyboard_config.boot = usb_device::Hid::Boot::Keyboard;
            s_state->keyboard = std::make_shared<usb_device::Hid>(std::move(keyboard_config));
        }

        err = s_state->device->add(s_state->control);
        if (err == ESP_OK) err = s_state->device->add(s_state->video.vendor);
        if (err == ESP_OK) err = s_state->device->add(s_state->audio.vendor);
        if (err == ESP_OK && s_state->speaker) err = s_state->device->add(s_state->speaker);
        if (err == ESP_OK && s_state->mouse) err = s_state->device->add(s_state->mouse);
        if (err == ESP_OK && s_state->keyboard) err = s_state->device->add(s_state->keyboard);
        if (err == ESP_OK) err = s_state->device->start();
    } else {
        MonitorEnvironment env;
        env.panel = &s_state->panel;
        env.panel_mutex = &s_state->panel_mutex;
        env.overlay_visible = [] { return s_state != nullptr && s_state->overlay_visible.load(); };
        env.status_changed = [](bool connected, bool active) {
            if (s_state == nullptr) return;
            s_state->configured = connected;
            s_state->monitor_active = active;
        };
        env.display_power = [](bool on) {
            if (s_state == nullptr) return;
            s_state->host_display_on = on;
            std::lock_guard<std::mutex> lock(s_state->panel_mutex);
            s_state->panel.set_power(on || s_state->overlay_visible.load());
        };
        env.set_brightness = [](int percent) {
            if (s_state == nullptr) return;
            std::lock_guard<std::mutex> lock(s_state->panel_mutex);
            s_state->panel.set_brightness_percent(percent);
        };
        if (mode == SCREENSTREAMER_MODE_DISPLAYLINK) {
            s_state->monitor = std::make_unique<DisplayLinkMonitor>(env);
        } else {
            s_state->monitor = std::make_unique<GudMonitor>(env);
        }
        err = s_state->monitor->start(*s_state->device);
        if (err == ESP_OK) err = s_state->device->start();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb device start: %s", esp_err_to_name(err));
        s_state->running = false;
        cleanup_state(s_state, true);
        s_state = nullptr;
        return ERROR_RESOURCE;
    }

    if (pc_app) {
        if (xTaskCreatePinnedToCore(video_task_main, "screenstreamer_video", kVideoTaskStack, nullptr,
                                    kVideoTaskPriority, &s_state->video_task, kVideoTaskCore) != pdPASS) {
            ESP_LOGE(TAG, "could not create video task");
            s_state->running = false;
            cleanup_state(s_state, true);
            s_state = nullptr;
            return ERROR_OUT_OF_MEMORY;
        }
        if (xTaskCreatePinnedToCore(audio_task_main, "screenstreamer_audio", kAudioTaskStack, nullptr,
                                    kAudioTaskPriority, &s_state->audio_task, kAudioTaskCore) != pdPASS) {
            ESP_LOGW(TAG, "could not create audio task");
            s_state->audio_task = nullptr;
        }
    }
    if (s_state->touch != nullptr) {
        if (xTaskCreatePinnedToCore(touch_task_main, "screenstreamer_touch", kTouchTaskStack, nullptr,
                                    kTouchTaskPriority, &s_state->touch_task, kTouchTaskCore) != pdPASS) {
            ESP_LOGW(TAG, "could not create touch task");
            device_put(s_state->touch);
            s_state->touch = nullptr;
            s_state->touch_task = nullptr;
        }
    }
    if (pc_app && s_state->keyboard_enabled && s_state->keyboard_device != nullptr) {
        if (xTaskCreatePinnedToCore(keyboard_task_main, "screenstreamer_key", kKeyboardTaskStack, nullptr,
                                    kKeyboardTaskPriority, &s_state->keyboard_task, kKeyboardTaskCore) != pdPASS) {
            ESP_LOGW(TAG, "could not create keyboard task");
            s_state->keyboard_task = nullptr;
        }
    }
    {
        lock_state();
        s_published = s_state;
        unlock_state();
    }
    ESP_LOGI(TAG, "USB high-speed device started (mode=%d mouse=%d keyboard=%d)", static_cast<int>(mode),
             s_state->mouse ? 1 : 0, s_state->keyboard ? 1 : 0);
    return ERROR_NONE;
}

error_t stop() {
    if (s_state == nullptr) return ERROR_NONE;
    lock_state();
    s_published = nullptr;
    unlock_state();
    if (!s_state->running) {
        delete s_state;
        s_state = nullptr;
        return ERROR_NONE;
    }
    s_state->running = false;
    s_state->configured = false;
    s_state->events.stop();
    end_session();
    if (s_state->video_queue != nullptr) {
        VideoJob quit = {};
        xQueueSend(s_state->video_queue, &quit, portMAX_DELAY);
    }
    if (s_state->video_exited != nullptr) {
        xSemaphoreTake(s_state->video_exited, portMAX_DELAY);
    }
    if (s_state->audio_task != nullptr && s_state->audio_queue != nullptr) {
        AudioJob quit = {};
        xQueueSend(s_state->audio_queue, &quit, portMAX_DELAY);
        if (s_state->audio_exited != nullptr) {
            xSemaphoreTake(s_state->audio_exited, portMAX_DELAY);
        }
    }
    if (s_state->touch_task != nullptr && s_state->touch_exited != nullptr) {
        xSemaphoreTake(s_state->touch_exited, portMAX_DELAY);
    }
    if (s_state->keyboard_task != nullptr && s_state->keyboard_exited != nullptr) {
        xSemaphoreTake(s_state->keyboard_exited, portMAX_DELAY);
    }
    // Device::stop() cancels the queued transfers and runs the callbacks on its task
    // before returning, so tear the functions down only after the device is gone.
    cleanup_state(s_state, true);
    s_state = nullptr;
    ESP_LOGI(TAG, "USB high-speed device stopped");
    return ERROR_NONE;
}

void get_status(ScreenStreamerStatus* out) {
    if (!out) return;
    *out = {};
    lock_state();
    State* state = s_published;
    if (state != nullptr) {
        out->running = state->running.load();
        out->configured = state->configured.load() && !state->suspended.load();
        out->active = out->configured &&
                      (state->mode == SCREENSTREAMER_MODE_PC_APP
                           ? state->session.load() != 0
                           : state->monitor_active.load());
        out->sessions = state->sessions.load();
        out->swaps = state->swaps.load();
        out->bytes = state->bytes.load();
        out->width = kPanelWidth;
        out->height = kPanelHeight;
        out->session = state->session.load();
        out->exit_requested = state->exit_requested.load();
        out->restart_requested = state->restart_requested.load();
    }
    unlock_state();
}

} // namespace screenstreamer

extern "C" error_t screenstreamer_start(ScreenStreamerMode mode) {
    return screenstreamer::start(mode, SCREENSTREAMER_OPTION_ALL);
}
extern "C" error_t screenstreamer_start_with_options(ScreenStreamerMode mode, uint32_t options) {
    return screenstreamer::start(mode, options);
}
extern "C" error_t screenstreamer_stop(void) { return screenstreamer::stop(); }
extern "C" error_t screenstreamer_get_status(struct ScreenStreamerStatus* out) {
    screenstreamer::get_status(out);
    return ERROR_NONE;
}
