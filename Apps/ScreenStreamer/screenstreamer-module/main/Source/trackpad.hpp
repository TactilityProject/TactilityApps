// SPDX-License-Identifier: GPL-3.0-only
// Gesture handling adapted from Tab5-Screen-Streamer's Trackpad (MIT, Hiroki Kawakami).
#pragma once

#include <cstdint>
#include <functional>
#include <mutex>

#include "usb_device_hid.hpp"

// Turns touch points into boot mouse reports: one finger moves the pointer, a tap clicks,
// a two-finger tap right-clicks, two fingers dragged scroll, and a tap followed by a touch
// that moves drags. The click delay is driven by tick() from the touch polling task.
class Trackpad {
public:
    using Sender = std::function<void(const usb_device::MouseReport& report)>;

    void set_sender(Sender sender);

    // Inactive, touches are ignored; going inactive releases the buttons.
    void set_active(bool active);

    // Points are in the coordinates the user sees.
    void touch(const uint16_t* xs, const uint16_t* ys, int count, int64_t now_us);
    void tick(int64_t now_us);

private:
    void begin(int x, int y, int count, int64_t now_us);
    void end(int64_t now_us);
    void move(int dx, int dy);
    void scroll(int dy);
    void click(uint8_t button);
    void set_buttons(uint8_t buttons);
    void flush_click();
    void send(int x, int y, int wheel);

    Sender send_;
    std::mutex lock_;
    bool active_ = false;
    uint8_t buttons_ = 0;
    bool down_ = false;
    int fingers_ = 0;
    int max_fingers_ = 0;
    int64_t start_us_ = 0;
    int start_x_ = 0, start_y_ = 0;
    int last_x_ = 0, last_y_ = 0;
    bool moved_ = false;
    bool drag_ = false;
    bool hold_clicked_ = false;
    bool click_pending_ = false;
    int64_t click_deadline_us_ = 0;
    float rest_x_ = 0, rest_y_ = 0, rest_wheel_ = 0;
};
