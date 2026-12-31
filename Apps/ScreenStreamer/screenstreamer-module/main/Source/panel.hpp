// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>

#include <tactility/device.h>
#include <tactility/error.h>

#include "screenstreamer_protocol.hpp"

// Draws streamed frames straight into the Tab5 panel's frame buffers (up to three).
// The Tactility LVGL module must be stopped before acquire() is called.
class StreamPanel {
public:
    enum class Buffer : uint8_t { Front = 0, Back = 1 };

    StreamPanel() = default;
    ~StreamPanel();

    error_t acquire();
    void release();

    bool acquired() const { return display_ != nullptr; }
    int width() const { return width_; }
    int height() const { return height_; }

    void clear();
    error_t fill(Buffer buffer, int x, int y, int w, int h, uint32_t rgb888);
    error_t write_rows(Buffer buffer, int y, int h, const uint8_t* pixels, uint32_t bytes);
    error_t write_lz4_rows(Buffer buffer, int y, int h, const uint8_t* lz4, uint32_t bytes);
    error_t decode_rows(Buffer buffer, int y, int h, const uint8_t* jpeg, uint32_t bytes);
    error_t blit(Buffer buffer, const tab5::DrawBlit& draw, const uint8_t* data, uint32_t bytes);
    error_t swap();

    void set_power(bool on);
    void set_brightness_percent(int percent);
    int brightness_percent() const { return brightness_percent_; }

    // Draws the waiting/status screen (rotated for landscape orientation 1) into both
    // framebuffers and puts it on screen.
    void show_waiting(bool connected);

    // Draws the full-screen menu overlay. pressed_button is 0 (none), 1 (Close) or 2 (Exit).
    void show_overlay(bool connected, bool active, int pressed_button);
    void hide_overlay();
    // Returns the overlay button at a logical landscape point: 0 none, 1 Close, 2 Exit.
    static int overlay_button_at(int logical_x, int logical_y);

    // Logical landscape canvas for USB Monitor modes (DisplayLink / GUD).
    error_t monitor_begin();
    void monitor_end();
    void monitor_clear();
    void monitor_stream_begin();
    void monitor_show_waiting(bool connected);
    // Returns true when the rect was drawn straight to the back panel framebuffer instead of the canvas.
    bool monitor_blit_rect(int x, int y, int w, int h, const uint8_t* rgb565);
    // Queues a logical RGB565 rect straight into the back panel framebuffer via PPA without
    // blocking. Call monitor_wait_blits() before flipping or reading the framebuffer.
    bool monitor_blit_async(int x, int y, int w, int h, const uint8_t* rgb565);
    // Blits rows [logical_y, logical_y + rows) of a contiguous 1280x720 RGB565 framebuffer
    // directly into the back framebuffer, rotated to the panel's native orientation.
    bool monitor_blit_logical_rows(const uint8_t* rgb565, int logical_y, int rows);
    void monitor_wait_blits();
    bool monitor_direct_active() const { return monitor_direct_ && !overlay_active_; }
    // Presents pending monitor work. Returns true when direct drawing is waiting for its
    // batching window to close and the caller should poll again. force skips the batching
    // wait (used by the DisplayLink worker); without force, coalesces GUD/rect updates.
    bool monitor_present(bool force = false);

private:
    uint8_t* fb(Buffer buffer);
    void sync_rows(Buffer buffer, int y, int h);
    void present_canvas(struct PixelBuffer* canvas);
    void clear_framebuffers();
    bool direct_blit(int x, int y, int w, int h, const uint8_t* rgb565);
    void damage_reset();
    void damage_invalidate();
    bool damage_drawing(int x, int y, int w, int h);
    void damage_drawn(int x, int y, int w, int h);
    bool damage_present();
    bool copy_area(int dst_index, int src_index, int x, int y, int w, int h);
    void snapshot_front_to_canvas();

    static constexpr int kMaxFramebuffers = 3;
    int active_fb_count() const;
    Device* display_ = nullptr;
    Device* backlight_ = nullptr;
    struct PixelBuffer* monitor_canvas_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    size_t stride_ = 0;
    int fb_count_ = 0;
    uint8_t* fb_[kMaxFramebuffers] = {};
    int front_ = 0;
    bool monitor_mode_ = false;
    void* srm_ = nullptr;
    void* blit_client_ = nullptr;
    void* blit_done_ = nullptr;
    int blit_pending_ = 0;
    void* jpeg_pipeline_ = nullptr;
    void* jpeg_strips_[2] = {};
    size_t jpeg_strip_bytes_ = 0;
    // 32x32 native-panel damage cells, one bit per cell row, for direct monitor rendering.
    static constexpr int kDamageCell = 32;
    static constexpr int kDamageMaxRows = 64;
    uint32_t damage_stale_[kMaxFramebuffers][kDamageMaxRows] = {};
    bool damage_pending_ = false;
    bool monitor_direct_ = false;
    bool monitor_streaming_ = false;
    bool monitor_canvas_dirty_ = false;
    bool monitor_direct_dirty_ = false;
    int64_t monitor_direct_first_us_ = 0;
    int64_t monitor_direct_last_us_ = 0;
    bool overlay_active_ = false;
    bool power_ = true;
    int brightness_percent_ = 80;
    uint8_t saved_brightness_ = 0;
    bool has_saved_brightness_ = false;
};
