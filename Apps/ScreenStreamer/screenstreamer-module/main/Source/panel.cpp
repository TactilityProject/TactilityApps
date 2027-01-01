// SPDX-License-Identifier: GPL-3.0-only
#include "panel.hpp"

#include <algorithm>
#include <cstring>

#include <driver/ppa.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <graphics/pixel_buffer.h>
#include <jpeg/jpeg.h>
#include <enhanced/jpeg_decode_enhanced.h>
#include <enhanced/jpeg_ppa_pipeline.h>

#include <gfx/Font.h>
#include <gfx/Surface.h>
#include <gfx/Text.h>

#include <tactility/drivers/backlight.h>
#include <tactility/drivers/display.h>
#include <tactility/freertos/freertos.h>
#include <tactility/freertos/semphr.h>

#include "lz4_block.h"

static const char* TAG = "screenstreamer_panel";

namespace {

constexpr int kRowAlign = 16;
constexpr uint32_t kScaleDenominator = 16;
constexpr int kLogicalWidth = 1280;
constexpr int kLogicalHeight = 720;

constexpr int kOverlayCloseX = 250;
constexpr int kOverlayCloseY = 520;
constexpr int kOverlayCloseW = 340;
constexpr int kOverlayCloseH = 90;
constexpr int kOverlayExitX = 690;
constexpr int kOverlayExitY = 520;
constexpr int kOverlayExitW = 340;
constexpr int kOverlayExitH = 90;

constexpr uint16_t kColorBackground = 0x0000;
constexpr uint16_t kColorPanel = 0x18e3;
constexpr uint16_t kColorBorder = 0x4208;
constexpr uint16_t kColorAccent = 0x07ff;
constexpr uint16_t kColorText = 0xffff;
constexpr uint16_t kColorMuted = 0x8410;
constexpr uint16_t kColorButton = 0x2945;
constexpr uint16_t kColorButtonPressed = 0x03ef;
constexpr uint16_t kColorExit = 0x7800;
constexpr uint16_t kColorExitPressed = 0xc000;

// Coalesce direct monitor blits into one panel flip. Present once the host pauses for a
// moment (frame/batch gap) or at the latest after this delay while data keeps arriving.
constexpr int64_t kMonitorDirectIdleUs = 2500;
constexpr int64_t kMonitorDirectMaxDelayUs = 16 * 1000;
constexpr int kMaxMonitorAsyncBlits = 8;

bool IRAM_ATTR monitor_blit_done_cb(ppa_client_handle_t, ppa_event_data_t*, void* done) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(done), &woken);
    return woken == pdTRUE;
}

ppa_srm_rotation_angle_t ppa_angle(uint8_t rotation) {
    switch (rotation) {
        case 1: return PPA_SRM_ROTATION_ANGLE_90;
        case 2: return PPA_SRM_ROTATION_ANGLE_180;
        case 3: return PPA_SRM_ROTATION_ANGLE_270;
        default: return PPA_SRM_ROTATION_ANGLE_0;
    }
}

uint16_t rgb888_to_rgb565(uint32_t color) {
    const uint32_t r = (color >> 16) & 0xff;
    const uint32_t g = (color >> 8) & 0xff;
    const uint32_t b = color & 0xff;
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

void draw_centered(gfx::Surface& surface, int center_x, int y, const char* text,
                   const gfx::Font& font, uint16_t color, uint8_t scale) {
    gfx::TextStyle style;
    style.font = &font;
    style.foreground = color;
    style.opaque = false;
    style.scale = scale;
    const int width = gfx::measureText(text, font, scale);
    surface.drawText(center_x - width / 2, y, text, style);
}

void draw_button(gfx::Surface& surface, int x, int y, int w, int h, const char* label,
                 bool pressed, uint16_t normal_color, uint16_t pressed_color) {
    surface.fillRect(x, y, w, h, pressed ? pressed_color : normal_color);
    surface.drawRect(x, y, w, h, kColorText);
    draw_centered(surface, x + w / 2, y + (h - gfx::FONT_DISPLAY.glyphHeight * 3) / 2,
                  label, gfx::FONT_DISPLAY, kColorText, 3);
}

void draw_waiting_canvas(PixelBuffer* canvas, bool connected, bool monitor) {
    gfx::Surface surface(canvas);
    surface.clear(kColorBackground);
    surface.fillRect(240, 280, 800, 2, kColorAccent);
    draw_centered(surface, kLogicalWidth / 2, 180, "SCREEN STREAMER", gfx::FONT_DISPLAY,
                  kColorText, 6);
    if (monitor) {
        draw_centered(surface, kLogicalWidth / 2, 320,
                      connected ? "Waiting for your computer to use Tab5 as a display"
                                : "Connect Tab5 to your computer",
                      gfx::FONT_8X16, kColorMuted, 2);
    } else {
        draw_centered(surface, kLogicalWidth / 2, 320,
                      connected ? "Open Tactility Screen Streamer and start streaming"
                                : "Connect Tab5 to your computer",
                      gfx::FONT_8X16, kColorMuted, 2);
    }
    draw_centered(surface, kLogicalWidth / 2, 450, "Swipe from the bottom-right corner for menu",
                  gfx::FONT_5X7, kColorMuted, 2);
}

} // namespace

StreamPanel::~StreamPanel() {
    release();
}

error_t StreamPanel::acquire() {
    if (display_ != nullptr) return ERROR_NONE;
    Device* display = nullptr;
    if (device_get_first_active_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) {
        ESP_LOGE(TAG, "no active display");
        return ERROR_NOT_FOUND;
    }
    if (display_get_color_format(display) != DISPLAY_COLOR_FORMAT_RGB565) {
        ESP_LOGE(TAG, "display is not RGB565");
        device_put(display);
        return ERROR_NOT_SUPPORTED;
    }
    width_ = display_get_resolution_x(display);
    height_ = display_get_resolution_y(display);
    stride_ = static_cast<size_t>(width_) * 2;
    fb_count_ = display_get_frame_buffer_count(display);
    if (fb_count_ < 2) {
        ESP_LOGE(TAG, "display has %d framebuffers, need 2", fb_count_);
        device_put(display);
        return ERROR_NOT_SUPPORTED;
    }
    if (fb_count_ > kMaxFramebuffers) fb_count_ = kMaxFramebuffers;
    for (int i = 0; i < fb_count_; i++) {
        void* buffer = nullptr;
        display_get_frame_buffer(display, static_cast<uint8_t>(i), &buffer);
        fb_[i] = static_cast<uint8_t*>(buffer);
        if (fb_[i] == nullptr) {
            ESP_LOGE(TAG, "display framebuffer %d unavailable", i);
            device_put(display);
            return ERROR_NOT_SUPPORTED;
        }
    }

    ppa_client_config_t config = {};
    config.oper_type = PPA_OPERATION_SRM;
    config.max_pending_trans_num = 1;
    ppa_client_handle_t srm = nullptr;
    if (ppa_register_client(&config, &srm) != ESP_OK) {
        ESP_LOGE(TAG, "ppa_register_client failed");
        device_put(display);
        return ERROR_RESOURCE;
    }
    srm_ = srm;

    ppa_client_config_t blit_config = {};
    blit_config.oper_type = PPA_OPERATION_SRM;
    blit_config.max_pending_trans_num = kMaxMonitorAsyncBlits;
    ppa_client_handle_t blit_client = nullptr;
    if (ppa_register_client(&blit_config, &blit_client) == ESP_OK) {
        ppa_event_callbacks_t callbacks = {};
        callbacks.on_trans_done = monitor_blit_done_cb;
        if (ppa_client_register_event_callbacks(blit_client, &callbacks) == ESP_OK) {
            blit_done_ = xSemaphoreCreateCounting(kMaxMonitorAsyncBlits, 0);
            if (blit_done_ != nullptr) {
                blit_client_ = blit_client;
                blit_pending_ = 0;
            }
        }
        if (blit_client_ == nullptr) ppa_unregister_client(blit_client);
    }

    // Internal DMA-capable strip buffers for the JPEG->PPA pipeline: 16 rows of up to
    // 1280 RGB565 pixels each. Fall back to PSRAM if internal memory is tight.
    jpeg_strip_bytes_ = 16 * 1280 * 2;
    for (int i = 0; i < 2; i++) {
        jpeg_strips_[i] = heap_caps_aligned_calloc(64, 1, jpeg_strip_bytes_,
                                                   MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (jpeg_strips_[i] == nullptr) {
            jpeg_strips_[i] = heap_caps_aligned_calloc(64, 1, jpeg_strip_bytes_,
                                                       MALLOC_CAP_DMA | MALLOC_CAP_SPIRAM);
        }
        if (jpeg_strips_[i] == nullptr) {
            ESP_LOGW(TAG, "no memory for JPEG strip buffer %d", i);
            break;
        }
    }
    if (jpeg_strips_[0] != nullptr) {
        jpeg_ppa_pipeline_cfg_t pipeline_config = {};
        pipeline_config.strip_bufs[0] = jpeg_strips_[0];
        pipeline_config.strip_bufs[1] = jpeg_strips_[1];
        pipeline_config.strip_buf_size = jpeg_strip_bytes_;
        pipeline_config.strip_color_mode = PPA_SRM_COLOR_MODE_RGB565;
        pipeline_config.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
        pipeline_config.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
        pipeline_config.yuv_full_range = true;
        pipeline_config.timeout_ms = 200;
        jpeg_ppa_pipeline_handle_t pipeline = nullptr;
        if (jpeg_ppa_pipeline_new(&pipeline_config, &pipeline) == ESP_OK) {
            jpeg_pipeline_ = pipeline;
        } else {
            ESP_LOGW(TAG, "JPEG pipeline unavailable");
        }
    }
    if (jpeg_pipeline_ == nullptr) {
        for (int i = 0; i < 2; i++) {
            heap_caps_free(jpeg_strips_[i]);
            jpeg_strips_[i] = nullptr;
        }
    }

    Device* backlight = nullptr;
    if (display_get_backlight(display, &backlight) == ERROR_NONE) {
        backlight_ = backlight;
    }

    display_ = display;
    front_ = 0;
    clear();
    display_draw_bitmap(display_, 0, 0, width_, height_, fb_[0]);
    ESP_LOGI(TAG, "panel acquired: %dx%d", width_, height_);
    return ERROR_NONE;
}

void StreamPanel::release() {
    monitor_end();
    if (display_ == nullptr) return;
    clear();
    display_draw_bitmap(display_, 0, 0, width_, height_, fb_[0]);
    if (jpeg_pipeline_ != nullptr) {
        jpeg_ppa_pipeline_del(static_cast<jpeg_ppa_pipeline_handle_t>(jpeg_pipeline_));
        jpeg_pipeline_ = nullptr;
    }
    for (int i = 0; i < 2; i++) {
        heap_caps_free(jpeg_strips_[i]);
        jpeg_strips_[i] = nullptr;
    }
    if (blit_client_ != nullptr) {
        monitor_wait_blits();
        ppa_unregister_client(static_cast<ppa_client_handle_t>(blit_client_));
        blit_client_ = nullptr;
    }
    if (blit_done_ != nullptr) {
        vSemaphoreDelete(static_cast<SemaphoreHandle_t>(blit_done_));
        blit_done_ = nullptr;
    }
    if (srm_ != nullptr) {
        ppa_unregister_client(static_cast<ppa_client_handle_t>(srm_));
        srm_ = nullptr;
    }
    if (backlight_ != nullptr) {
        device_put(backlight_);
        backlight_ = nullptr;
    }
    device_put(display_);
    display_ = nullptr;
    for (int i = 0; i < kMaxFramebuffers; i++) fb_[i] = nullptr;
    fb_count_ = 0;
    monitor_mode_ = false;
    ESP_LOGI(TAG, "panel released");
}

int StreamPanel::active_fb_count() const {
    // The PC App protocol advertises two framebuffers and assumes the previous front stays
    // available as the next back buffer. Monitor modes use all available buffers to rotate
    // through them without reusing a buffer that may still be scanned out.
    if (!monitor_mode_) return fb_count_ >= 2 ? 2 : fb_count_;
    return fb_count_;
}

uint8_t* StreamPanel::fb(Buffer buffer) {
    if (display_ == nullptr) return nullptr;
    const int index = buffer == Buffer::Front
                          ? front_
                          : (front_ + 1) % active_fb_count();
    return fb_[index];
}

void StreamPanel::sync_rows(Buffer buffer, int y, int h) {
    uint8_t* target = fb(buffer);
    if (target == nullptr || y < 0 || h <= 0 || y + h > height_) return;
    esp_cache_msync(target + static_cast<size_t>(y) * stride_, static_cast<size_t>(h) * stride_,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

void StreamPanel::clear() {
    if (display_ == nullptr) return;
    const size_t bytes = stride_ * static_cast<size_t>(height_);
    for (int i = 0; i < fb_count_; i++) {
        memset(fb_[i], 0, bytes);
        esp_cache_msync(fb_[i], bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
}

error_t StreamPanel::fill(Buffer buffer, int x, int y, int w, int h, uint32_t rgb888) {
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > width_ || y + h > height_) {
        return ERROR_INVALID_ARGUMENT;
    }
    uint8_t* target = fb(buffer) + static_cast<size_t>(y) * stride_;
    const uint16_t pixel = rgb888_to_rgb565(rgb888);
    for (int row = 0; row < h; row++) {
        auto* line = reinterpret_cast<uint16_t*>(target + static_cast<size_t>(row) * stride_) + x;
        std::fill_n(line, w, pixel);
    }
    sync_rows(buffer, y, h);
    return ERROR_NONE;
}

error_t StreamPanel::write_rows(Buffer buffer, int y, int h, const uint8_t* pixels, uint32_t bytes) {
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    if (y < 0 || h <= 0 || y + h > height_ || y % kRowAlign || h % kRowAlign) {
        return ERROR_INVALID_ARGUMENT;
    }
    const size_t row_bytes = static_cast<size_t>(h) * stride_;
    if (bytes != row_bytes) return ERROR_INVALID_ARGUMENT;
    memcpy(fb(buffer) + static_cast<size_t>(y) * stride_, pixels, row_bytes);
    sync_rows(buffer, y, h);
    return ERROR_NONE;
}

error_t StreamPanel::write_lz4_rows(Buffer buffer, int y, int h, const uint8_t* lz4, uint32_t bytes) {
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    if (y < 0 || h <= 0 || y + h > height_ || y % kRowAlign || h % kRowAlign) {
        return ERROR_INVALID_ARGUMENT;
    }
    const size_t row_bytes = static_cast<size_t>(h) * stride_;
    uint8_t* dst = fb(buffer) + static_cast<size_t>(y) * stride_;
    const ptrdiff_t written = lz4_block_decompress(lz4, bytes, dst, row_bytes);
    if (written != static_cast<ptrdiff_t>(row_bytes)) {
        ESP_LOGW(TAG, "lz4 rows at %d: %d of %u bytes", y, static_cast<int>(written), static_cast<unsigned>(row_bytes));
        return ERROR_RESOURCE;
    }
    sync_rows(buffer, y, h);
    return ERROR_NONE;
}

error_t StreamPanel::decode_rows(Buffer buffer, int y, int h, const uint8_t* jpeg, uint32_t bytes) {
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    if (y < 0 || h <= 0 || y + h > height_ || y % kRowAlign || h % kRowAlign) {
        return ERROR_INVALID_ARGUMENT;
    }
    if (jpeg_pipeline_ != nullptr) {
        jpeg_enh_frame_info_t info = {};
        uint8_t* dst = fb(buffer) + static_cast<size_t>(y) * stride_;
        const esp_err_t result = jpeg_enh_decoder_process(
            jpeg_ppa_pipeline_get_decoder(static_cast<jpeg_ppa_pipeline_handle_t>(jpeg_pipeline_)),
            jpeg, bytes, dst, static_cast<size_t>(h) * stride_, &info);
        if (result == ESP_OK) {
            if (info.origin_w == static_cast<uint32_t>(width_) &&
                info.origin_h == static_cast<uint32_t>(h)) {
                return ERROR_NONE;
            }
            ESP_LOGW(TAG, "jpeg rows at %d: got %ux%u, expected %dx%d", y,
                     static_cast<unsigned>(info.origin_w), static_cast<unsigned>(info.origin_h),
                     width_, h);
            return ERROR_INVALID_ARGUMENT;
        }
        ESP_LOGW(TAG, "jpeg rows at %d: direct decode failed (%s)", y, esp_err_to_name(result));
    }
    const JpegDecodeConfig config = {
        .format = DISPLAY_COLOR_FORMAT_RGB565,
        .scale = JPEG_SCALE_1_1,
    };
    PixelBuffer* image = nullptr;
    const error_t error = jpeg_decode(jpeg, bytes, &config, &image);
    if (error != ERROR_NONE || image == nullptr) {
        ESP_LOGW(TAG, "jpeg rows at %d: decode failed (%s)", y, error_to_string(error));
        return ERROR_RESOURCE;
    }
    const int w = pixel_buffer_get_width(image);
    const int ih = pixel_buffer_get_height(image);
    if (w != width_ || ih != h) {
        ESP_LOGW(TAG, "jpeg rows at %d: got %dx%d, expected %dx%d", y, w, ih, width_, h);
        pixel_buffer_free(image);
        return ERROR_INVALID_ARGUMENT;
    }
    const size_t src_stride = pixel_buffer_get_stride_bytes(image);
    const uint8_t* src = static_cast<const uint8_t*>(pixel_buffer_get_data(image));
    uint8_t* dst = fb(buffer) + static_cast<size_t>(y) * stride_;
    for (int row = 0; row < h; row++) {
        memcpy(dst + static_cast<size_t>(row) * stride_, src + static_cast<size_t>(row) * src_stride, stride_);
    }
    pixel_buffer_free(image);
    sync_rows(buffer, y, h);
    return ERROR_NONE;
}

error_t StreamPanel::blit(Buffer buffer, const tab5::DrawBlit& draw, const uint8_t* data, uint32_t bytes) {
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    if (draw.rotation > 3 || draw.src_w == 0 || draw.src_h == 0 || draw.dst_w == 0 || draw.dst_h == 0) {
        return ERROR_INVALID_ARGUMENT;
    }
    if (draw.dst_x + draw.dst_w > width_ || draw.dst_y + draw.dst_h > height_) {
        return ERROR_INVALID_ARGUMENT;
    }
    if (draw.src_w > 1280 || draw.src_h > 1280) return ERROR_NOT_SUPPORTED;

    const bool transposed = draw.rotation == 1 || draw.rotation == 3;
    const uint32_t out_x = (transposed ? draw.dst_h : draw.dst_w) * kScaleDenominator;
    const uint32_t out_y = (transposed ? draw.dst_w : draw.dst_h) * kScaleDenominator;
    if (out_x % draw.src_w || out_y % draw.src_h) return ERROR_NOT_SUPPORTED;
    const uint32_t scale_x = out_x / draw.src_w;
    const uint32_t scale_y = out_y / draw.src_h;
    if (scale_x == 0 || scale_y == 0) return ERROR_NOT_SUPPORTED;

    PixelBuffer* image = nullptr;
    const auto encoding = static_cast<tab5::Encoding>(draw.encoding);
    if (encoding == tab5::Encoding::Jpeg && jpeg_pipeline_ != nullptr) {
        jpeg_ppa_output_t output = {};
        output.buffer = fb(buffer);
        output.buffer_size = stride_ * static_cast<size_t>(height_);
        output.pic_w = width_;
        output.pic_h = height_;
        output.color_mode = PPA_SRM_COLOR_MODE_RGB565;
        jpeg_ppa_transform_t transform = {};
        transform.rotation = ppa_angle(draw.rotation);
        transform.scale_x = static_cast<float>(scale_x) / kScaleDenominator;
        transform.scale_y = static_cast<float>(scale_y) / kScaleDenominator;
        transform.out_offset_x = draw.dst_x;
        transform.out_offset_y = draw.dst_y;
        jpeg_enh_frame_info_t info = {};
        const esp_err_t result = jpeg_ppa_pipeline_process(
            static_cast<jpeg_ppa_pipeline_handle_t>(jpeg_pipeline_), data, bytes, &output,
            &transform, &info);
        if (result == ESP_OK) {
            if (info.origin_w != static_cast<uint32_t>(draw.src_w) ||
                info.origin_h != static_cast<uint32_t>(draw.src_h)) {
                ESP_LOGW(TAG, "jpeg blit: %ux%u, expected %dx%d",
                         static_cast<unsigned>(info.origin_w), static_cast<unsigned>(info.origin_h),
                         draw.src_w, draw.src_h);
                return ERROR_INVALID_ARGUMENT;
            }
            return ERROR_NONE;
        }
        ESP_LOGW(TAG, "jpeg blit: %s", esp_err_to_name(result));
    }
    if (encoding == tab5::Encoding::Jpeg) {
        const JpegDecodeConfig config = {
            .format = DISPLAY_COLOR_FORMAT_RGB565,
            .scale = JPEG_SCALE_1_1,
        };
        const error_t error = jpeg_decode(data, bytes, &config, &image);
        if (error != ERROR_NONE || image == nullptr) {
            ESP_LOGW(TAG, "jpeg blit: decode failed (%s)", error_to_string(error));
            return ERROR_RESOURCE;
        }
        if (pixel_buffer_get_width(image) != draw.src_w || pixel_buffer_get_height(image) != draw.src_h) {
            ESP_LOGW(TAG, "jpeg blit: %dx%d, expected %dx%d", pixel_buffer_get_width(image),
                     pixel_buffer_get_height(image), draw.src_w, draw.src_h);
            pixel_buffer_free(image);
            return ERROR_INVALID_ARGUMENT;
        }
    } else {
        if (draw.src_format != static_cast<uint8_t>(tab5::PixelFormat::Rgb565)) {
            return ERROR_NOT_SUPPORTED;
        }
        image = pixel_buffer_create(DISPLAY_COLOR_FORMAT_RGB565, draw.src_w, draw.src_h);
        if (image == nullptr) return ERROR_OUT_OF_MEMORY;
        uint8_t* dst = static_cast<uint8_t*>(pixel_buffer_get_data(image));
        const size_t expected = static_cast<size_t>(draw.src_w) * draw.src_h * 2;
        if (encoding == tab5::Encoding::Raw) {
            if (bytes != expected) {
                pixel_buffer_free(image);
                return ERROR_INVALID_ARGUMENT;
            }
            memcpy(dst, data, expected);
        } else if (encoding == tab5::Encoding::Lz4) {
            const ptrdiff_t written = lz4_block_decompress(data, bytes, dst, expected);
            if (written != static_cast<ptrdiff_t>(expected)) {
                pixel_buffer_free(image);
                return ERROR_RESOURCE;
            }
        } else {
            pixel_buffer_free(image);
            return ERROR_NOT_SUPPORTED;
        }
        pixel_buffer_msync(image, 0, 0, draw.src_w, draw.src_h);
    }

    ppa_srm_oper_config_t config = {};
    config.in.buffer = pixel_buffer_get_data(image);
    config.in.pic_w = draw.src_w;
    config.in.pic_h = draw.src_h;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.block_w = draw.src_w;
    config.in.block_h = draw.src_h;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = fb(buffer);
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = draw.dst_x;
    config.out.block_offset_y = draw.dst_y;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = ppa_angle(draw.rotation);
    config.scale_x = static_cast<float>(scale_x) / kScaleDenominator;
    config.scale_y = static_cast<float>(scale_y) / kScaleDenominator;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    const esp_err_t err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
    pixel_buffer_free(image);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ppa blit failed: %s", esp_err_to_name(err));
        return ERROR_RESOURCE;
    }
    return ERROR_NONE;
}

error_t StreamPanel::swap() {
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    front_ = (front_ + 1) % active_fb_count();
    return display_draw_bitmap(display_, 0, 0, width_, height_, fb_[front_]);
}

void StreamPanel::set_power(bool on) {
    if (power_ == on) return;
    power_ = on;
    if (backlight_ == nullptr) return;
    if (!on) {
        uint8_t current = 0;
        if (backlight_get_brightness(backlight_, &current) == ERROR_NONE) {
            saved_brightness_ = current;
            has_saved_brightness_ = true;
        }
        backlight_set_brightness(backlight_, backlight_get_min_brightness(backlight_));
    } else {
        // Brightness changes made while the display was off apply now.
        set_brightness_percent(brightness_percent_);
    }
}

void StreamPanel::present_canvas(PixelBuffer* canvas) {
    if (display_ == nullptr || srm_ == nullptr || canvas == nullptr) return;
    pixel_buffer_msync(canvas, 0, 0, kLogicalWidth, kLogicalHeight);
    ppa_srm_oper_config_t config = {};
    config.in.buffer = pixel_buffer_get_data(canvas);
    config.in.pic_w = kLogicalWidth;
    config.in.pic_h = kLogicalHeight;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.block_w = kLogicalWidth;
    config.in.block_h = kLogicalHeight;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = 0;
    config.out.block_offset_y = 0;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    config.scale_x = 1;
    config.scale_y = 1;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    for (int i = 0; i < fb_count_; i++) {
        config.out.buffer = fb_[i];
        const esp_err_t err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "canvas blit failed: %s", esp_err_to_name(err));
            break;
        }
    }
    front_ = 0;
    display_draw_bitmap(display_, 0, 0, width_, height_, fb_[0]);
}

void StreamPanel::show_waiting(bool connected) {
    if (display_ == nullptr || srm_ == nullptr) return;
    overlay_active_ = false;
    monitor_direct_ = false;
    monitor_streaming_ = false;
    monitor_canvas_dirty_ = false;
    PixelBuffer* canvas = pixel_buffer_create(DISPLAY_COLOR_FORMAT_RGB565, kLogicalWidth, kLogicalHeight);
    if (canvas == nullptr) return;
    draw_waiting_canvas(canvas, connected, false);
    present_canvas(canvas);
    pixel_buffer_free(canvas);
}

void StreamPanel::clear_framebuffers() {
    if (display_ == nullptr) return;
    const size_t bytes = stride_ * static_cast<size_t>(height_);
    for (int i = 0; i < fb_count_; i++) {
        memset(fb_[i], 0, bytes);
        esp_cache_msync(fb_[i], bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
}

void StreamPanel::damage_reset() {
    memset(damage_stale_, 0, sizeof(damage_stale_));
    damage_pending_ = false;
}

void StreamPanel::damage_invalidate() {
    const int cell_rows = (height_ + kDamageCell - 1) / kDamageCell;
    const int cell_cols = (width_ + kDamageCell - 1) / kDamageCell;
    const uint32_t all = cell_cols >= 32 ? UINT32_MAX : (1u << cell_cols) - 1;
    for (int i = 0; i < fb_count_ && i < kMaxFramebuffers; i++) {
        for (int row = 0; row < cell_rows && row < kDamageMaxRows; row++) {
            damage_stale_[i][row] = i == front_ ? 0 : all;
        }
    }
    damage_pending_ = false;
}

bool StreamPanel::copy_area(int dst_index, int src_index, int x, int y, int w, int h) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > width_ || y + h > height_) return false;
    if (dst_index < 0 || dst_index >= fb_count_ || src_index < 0 || src_index >= fb_count_) return false;
    ppa_srm_oper_config_t config = {};
    config.in.buffer = fb_[src_index];
    config.in.pic_w = width_;
    config.in.pic_h = height_;
    config.in.block_offset_x = x;
    config.in.block_offset_y = y;
    config.in.block_w = w;
    config.in.block_h = h;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = fb_[dst_index];
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = x;
    config.out.block_offset_y = y;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
    config.scale_x = 1;
    config.scale_y = 1;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    return ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config) == ESP_OK;
}

bool StreamPanel::damage_drawing(int x, int y, int w, int h) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > width_ || y + h > height_) return false;
    const int back = (front_ + 1) % fb_count_;
    const int x0 = x, x1 = x + w, y0 = y, y1 = y + h;
    const int cell_cols = (width_ + kDamageCell - 1) / kDamageCell;
    uint32_t touched = 0;
    for (int cell = x0 / kDamageCell; cell < cell_cols && cell * kDamageCell < x1; cell++) {
        touched |= 1u << cell;
    }
    uint32_t covered = 0;
    for (int cell = x0 / kDamageCell; cell < cell_cols && cell * kDamageCell < x1; cell++) {
        if (cell * kDamageCell >= x0 && std::min((cell + 1) * kDamageCell, width_) <= x1) {
            covered |= 1u << cell;
        }
    }
    const int first = y0 / kDamageCell;
    const int last = (y1 - 1) / kDamageCell;
    for (int row = first; row <= last && row < kDamageMaxRows; row++) {
        const bool whole_row = row * kDamageCell >= y0 &&
                               std::min((row + 1) * kDamageCell, height_) <= y1;
        uint32_t missing = damage_stale_[back][row] & touched &
                           ~(whole_row ? covered : 0);
        damage_stale_[back][row] &= ~touched;
        while (missing) {
            const int start = __builtin_ctz(missing);
            const uint32_t rest = ~(missing >> start);
            const int length = rest ? __builtin_ctz(rest) : 32 - start;
            const int cx = start * kDamageCell;
            const int cw = std::min(length * kDamageCell, width_ - cx);
            const int cy = row * kDamageCell;
            const int ch = std::min(kDamageCell, height_ - cy);
            if (cw > 0 && ch > 0 && !copy_area(back, front_, cx, cy, cw, ch)) return false;
            const uint32_t run = length >= 32 ? UINT32_MAX : (1u << length) - 1;
            missing &= ~(run << start);
        }
    }
    return true;
}

void StreamPanel::damage_drawn(int x, int y, int w, int h) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > width_ || y + h > height_) return;
    const int back = (front_ + 1) % fb_count_;
    const int x0 = x, x1 = x + w, y0 = y, y1 = y + h;
    const int cell_cols = (width_ + kDamageCell - 1) / kDamageCell;
    uint32_t touched = 0;
    for (int cell = x0 / kDamageCell; cell < cell_cols && cell * kDamageCell < x1; cell++) {
        touched |= 1u << cell;
    }
    for (int i = 0; i < fb_count_ && i < kMaxFramebuffers; i++) {
        if (i == back) continue;
        for (int row = y0 / kDamageCell; row <= (y1 - 1) / kDamageCell && row < kDamageMaxRows; row++) {
            damage_stale_[i][row] |= touched;
        }
    }
    damage_pending_ = true;
}

bool StreamPanel::damage_present() {
    const int back = (front_ + 1) % fb_count_;
    const int cell_rows = (height_ + kDamageCell - 1) / kDamageCell;
    for (int row = 0; row < cell_rows && row < kDamageMaxRows; row++) {
        uint32_t missing = damage_stale_[back][row];
        damage_stale_[back][row] = 0;
        while (missing) {
            const int start = __builtin_ctz(missing);
            const uint32_t rest = ~(missing >> start);
            const int length = rest ? __builtin_ctz(rest) : 32 - start;
            const int cx = start * kDamageCell;
            const int cw = std::min(length * kDamageCell, width_ - cx);
            const int cy = row * kDamageCell;
            const int ch = std::min(kDamageCell, height_ - cy);
            if (cw > 0 && ch > 0 && !copy_area(back, front_, cx, cy, cw, ch)) return false;
            const uint32_t run = length >= 32 ? UINT32_MAX : (1u << length) - 1;
            missing &= ~(run << start);
        }
    }
    front_ = back;
    damage_pending_ = false;
    return true;
}

bool StreamPanel::direct_blit(int x, int y, int w, int h, const uint8_t* rgb565) {
    if (display_ == nullptr || srm_ == nullptr || rgb565 == nullptr) return false;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > kLogicalWidth || y + h > kLogicalHeight) {
        return false;
    }
    const int native_x = y;
    const int native_y = height_ - x - w;
    const int native_w = h;
    const int native_h = w;
    if (native_x < 0 || native_y < 0 || native_x + native_w > width_ ||
        native_y + native_h > height_) {
        return false;
    }
    if (!damage_drawing(native_x, native_y, native_w, native_h)) return false;
    const int back = (front_ + 1) % fb_count_;
    ppa_srm_oper_config_t config = {};
    config.in.buffer = rgb565;
    config.in.pic_w = w;
    config.in.pic_h = h;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.block_w = w;
    config.in.block_h = h;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = fb_[back];
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = native_x;
    config.out.block_offset_y = native_y;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    config.scale_x = 1;
    config.scale_y = 1;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    const esp_err_t err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "monitor direct blit failed: %s", esp_err_to_name(err));
        return false;
    }
    damage_drawn(native_x, native_y, native_w, native_h);
    const int64_t now = esp_timer_get_time();
    if (!monitor_direct_dirty_) {
        monitor_direct_dirty_ = true;
        monitor_direct_first_us_ = now;
    }
    monitor_direct_last_us_ = now;
    return true;
}

bool StreamPanel::monitor_blit_async(int x, int y, int w, int h, const uint8_t* rgb565) {
    if (display_ == nullptr || rgb565 == nullptr) return false;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > kLogicalWidth || y + h > kLogicalHeight) {
        return false;
    }
    const int native_x = y;
    const int native_y = height_ - x - w;
    const int native_w = h;
    const int native_h = w;
    if (native_x < 0 || native_y < 0 || native_x + native_w > width_ ||
        native_y + native_h > height_) {
        return false;
    }
    if (!damage_drawing(native_x, native_y, native_w, native_h)) return false;
    const int back = (front_ + 1) % fb_count_;
    ppa_srm_oper_config_t config = {};
    config.in.buffer = rgb565;
    config.in.pic_w = w;
    config.in.pic_h = h;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.block_w = w;
    config.in.block_h = h;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = fb_[back];
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = native_x;
    config.out.block_offset_y = native_y;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    config.scale_x = 1;
    config.scale_y = 1;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (blit_client_ != nullptr && blit_done_ != nullptr) {
        if (blit_pending_ >= kMaxMonitorAsyncBlits) {
            if (xSemaphoreTake(static_cast<SemaphoreHandle_t>(blit_done_), portMAX_DELAY) == pdTRUE) {
                blit_pending_--;
            }
        }
        config.mode = PPA_TRANS_MODE_NON_BLOCKING;
        config.user_data = blit_done_;
        err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(blit_client_), &config);
        if (err == ESP_OK) blit_pending_++;
    } else if (srm_ != nullptr) {
        config.mode = PPA_TRANS_MODE_BLOCKING;
        err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "monitor async blit failed: %s", esp_err_to_name(err));
        return false;
    }
    damage_drawn(native_x, native_y, native_w, native_h);
    const int64_t now = esp_timer_get_time();
    if (!monitor_direct_dirty_) {
        monitor_direct_dirty_ = true;
        monitor_direct_first_us_ = now;
    }
    monitor_direct_last_us_ = now;
    return true;
}

bool StreamPanel::monitor_blit_logical_rows(const uint8_t* rgb565, int logical_y, int rows) {
    if (display_ == nullptr || rgb565 == nullptr) return false;
    if (logical_y < 0 || rows <= 0 || logical_y + rows > kLogicalHeight) return false;
    const int native_x = logical_y;
    const int native_y = 0;
    const int native_w = rows;
    const int native_h = kLogicalWidth;
    if (native_x < 0 || native_x + native_w > width_ || native_h > height_) {
        return false;
    }
    if (!damage_drawing(native_x, native_y, native_w, native_h)) return false;
    const int back = (front_ + 1) % fb_count_;
    ppa_srm_oper_config_t config = {};
    config.in.buffer = rgb565;
    config.in.pic_w = kLogicalWidth;
    config.in.pic_h = kLogicalHeight;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = logical_y;
    config.in.block_w = kLogicalWidth;
    config.in.block_h = rows;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = fb_[back];
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = native_x;
    config.out.block_offset_y = native_y;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    config.scale_x = 1;
    config.scale_y = 1;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (blit_client_ != nullptr && blit_done_ != nullptr) {
        if (blit_pending_ >= kMaxMonitorAsyncBlits) {
            if (xSemaphoreTake(static_cast<SemaphoreHandle_t>(blit_done_), portMAX_DELAY) == pdTRUE) {
                blit_pending_--;
            }
        }
        config.mode = PPA_TRANS_MODE_NON_BLOCKING;
        config.user_data = blit_done_;
        err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(blit_client_), &config);
        if (err == ESP_OK) blit_pending_++;
    } else if (srm_ != nullptr) {
        config.mode = PPA_TRANS_MODE_BLOCKING;
        err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "monitor logical blit failed: %s", esp_err_to_name(err));
        return false;
    }
    damage_drawn(native_x, native_y, native_w, native_h);
    const int64_t now = esp_timer_get_time();
    if (!monitor_direct_dirty_) {
        monitor_direct_dirty_ = true;
        monitor_direct_first_us_ = now;
    }
    monitor_direct_last_us_ = now;
    return true;
}

void StreamPanel::monitor_wait_blits() {
    if (blit_done_ == nullptr) return;
    while (blit_pending_ > 0) {
        if (xSemaphoreTake(static_cast<SemaphoreHandle_t>(blit_done_), portMAX_DELAY) != pdTRUE) break;
        blit_pending_--;
    }
}
void StreamPanel::snapshot_front_to_canvas() {
    monitor_wait_blits();
    if (monitor_canvas_ == nullptr || display_ == nullptr || srm_ == nullptr) return;
    uint8_t* data = static_cast<uint8_t*>(pixel_buffer_get_data(monitor_canvas_));
    const size_t bytes = pixel_buffer_get_stride_bytes(monitor_canvas_) *
                         static_cast<size_t>(pixel_buffer_get_height(monitor_canvas_));
    ppa_srm_oper_config_t config = {};
    config.in.buffer = fb_[front_];
    config.in.pic_w = width_;
    config.in.pic_h = height_;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.block_w = width_;
    config.in.block_h = height_;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = data;
    config.out.buffer_size = bytes;
    config.out.pic_w = kLogicalWidth;
    config.out.pic_h = kLogicalHeight;
    config.out.block_offset_x = 0;
    config.out.block_offset_y = 0;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_270;
    config.scale_x = 1;
    config.scale_y = 1;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    const esp_err_t err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "monitor snapshot failed: %s", esp_err_to_name(err));
        return;
    }
    esp_cache_msync(data, bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
}

error_t StreamPanel::monitor_begin() {
    if (monitor_canvas_ != nullptr) return ERROR_NONE;
    if (display_ == nullptr) return ERROR_INVALID_STATE;
    monitor_mode_ = true;
    monitor_canvas_ = pixel_buffer_create(DISPLAY_COLOR_FORMAT_RGB565, kLogicalWidth, kLogicalHeight);
    if (monitor_canvas_ == nullptr) return ERROR_OUT_OF_MEMORY;
    monitor_direct_ = false;
    monitor_streaming_ = false;
    monitor_canvas_dirty_ = false;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    damage_reset();
    monitor_clear();
    front_ = 0;
    clear();
    display_draw_bitmap(display_, 0, 0, width_, height_, fb_[0]);
    return ERROR_NONE;
}

void StreamPanel::monitor_end() {
    monitor_wait_blits();
    if (monitor_canvas_ != nullptr) {
        pixel_buffer_free(monitor_canvas_);
        monitor_canvas_ = nullptr;
    }
    monitor_mode_ = false;
    monitor_direct_ = false;
    monitor_streaming_ = false;
    monitor_canvas_dirty_ = false;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    damage_reset();
}

void StreamPanel::monitor_clear() {
    monitor_wait_blits();
    if (monitor_canvas_ == nullptr) return;
    uint8_t* data = static_cast<uint8_t*>(pixel_buffer_get_data(monitor_canvas_));
    const size_t bytes = pixel_buffer_get_stride_bytes(monitor_canvas_) *
                         static_cast<size_t>(pixel_buffer_get_height(monitor_canvas_));
    memset(data, 0, bytes);
    monitor_canvas_dirty_ = true;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    if (monitor_direct_ && !overlay_active_) {
        clear_framebuffers();
        damage_reset();
        front_ = 0;
        display_draw_bitmap(display_, 0, 0, width_, height_, fb_[0]);
    }
}

void StreamPanel::monitor_stream_begin() {
    monitor_wait_blits();
    if (display_ == nullptr || monitor_canvas_ == nullptr) return;
    monitor_streaming_ = true;
    if (overlay_active_) {
        monitor_direct_ = false;
        uint8_t* data = static_cast<uint8_t*>(pixel_buffer_get_data(monitor_canvas_));
        const size_t bytes = pixel_buffer_get_stride_bytes(monitor_canvas_) *
                             static_cast<size_t>(pixel_buffer_get_height(monitor_canvas_));
        memset(data, 0, bytes);
        monitor_canvas_dirty_ = true;
        return;
    }
    monitor_direct_ = true;
    monitor_canvas_dirty_ = false;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    clear_framebuffers();
    damage_reset();
    front_ = 0;
    display_draw_bitmap(display_, 0, 0, width_, height_, fb_[0]);
}

void StreamPanel::monitor_show_waiting(bool connected) {
    if (monitor_canvas_ == nullptr) return;
    monitor_direct_ = false;
    monitor_streaming_ = false;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    draw_waiting_canvas(monitor_canvas_, connected, true);
    monitor_canvas_dirty_ = true;
}

bool StreamPanel::monitor_blit_rect(int x, int y, int w, int h, const uint8_t* rgb565) {
    if (monitor_canvas_ == nullptr || rgb565 == nullptr) return false;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > kLogicalWidth || y + h > kLogicalHeight) {
        return false;
    }
    if (monitor_direct_active() && direct_blit(x, y, w, h, rgb565)) {
        return true;
    }
    uint8_t* data = static_cast<uint8_t*>(pixel_buffer_get_data(monitor_canvas_));
    const size_t stride = pixel_buffer_get_stride_bytes(monitor_canvas_);
    const size_t src_stride = static_cast<size_t>(w) * 2;
    for (int row = 0; row < h; row++) {
        uint8_t* dst = data + static_cast<size_t>(y + row) * stride + static_cast<size_t>(x) * 2;
        const uint8_t* src = rgb565 + static_cast<size_t>(row) * src_stride;
        if (dst != src) memcpy(dst, src, src_stride);
    }
    monitor_canvas_dirty_ = true;
    return false;
}

bool StreamPanel::monitor_present(bool force) {
    if (monitor_canvas_ == nullptr || display_ == nullptr || srm_ == nullptr) return false;
    if (overlay_active_) return false;
    if (monitor_direct_ && !monitor_canvas_dirty_) {
        monitor_wait_blits();
        if (!monitor_direct_dirty_ || !damage_pending_) return false;
        const int64_t now = esp_timer_get_time();
        if (!force && now - monitor_direct_last_us_ < kMonitorDirectIdleUs &&
            now - monitor_direct_first_us_ < kMonitorDirectMaxDelayUs) {
            return true;
        }
        if (!damage_present()) {
            ESP_LOGW(TAG, "monitor damage present failed");
            monitor_direct_dirty_ = false;
            monitor_direct_first_us_ = 0;
            monitor_direct_last_us_ = 0;
            return false;
        }
        display_draw_bitmap(display_, 0, 0, width_, height_, fb_[front_]);
        monitor_direct_dirty_ = false;
        monitor_direct_first_us_ = 0;
        monitor_direct_last_us_ = 0;
        return false;
    }
    if (!monitor_canvas_dirty_) return false;
    monitor_wait_blits();
    pixel_buffer_msync(monitor_canvas_, 0, 0, kLogicalWidth, kLogicalHeight);
    const int back = (front_ + 1) % fb_count_;
    ppa_srm_oper_config_t config = {};
    config.in.buffer = pixel_buffer_get_data(monitor_canvas_);
    config.in.pic_w = kLogicalWidth;
    config.in.pic_h = kLogicalHeight;
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.block_w = kLogicalWidth;
    config.in.block_h = kLogicalHeight;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = fb_[back];
    config.out.buffer_size = stride_ * static_cast<size_t>(height_);
    config.out.pic_w = width_;
    config.out.pic_h = height_;
    config.out.block_offset_x = 0;
    config.out.block_offset_y = 0;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    config.scale_x = 1;
    config.scale_y = 1;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    const esp_err_t err = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(srm_), &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "monitor present failed: %s", esp_err_to_name(err));
        return false;
    }
    front_ = back;
    monitor_canvas_dirty_ = false;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    if (monitor_streaming_) {
        monitor_direct_ = true;
        damage_invalidate();
    } else {
        monitor_direct_ = false;
        damage_reset();
    }
    display_draw_bitmap(display_, 0, 0, width_, height_, fb_[front_]);
    return false;
}

void StreamPanel::show_overlay(bool connected, bool active, int pressed_button) {
    if (display_ == nullptr || srm_ == nullptr) return;
    if (monitor_direct_ && monitor_streaming_ && monitor_canvas_ != nullptr) {
        monitor_wait_blits();
        if (monitor_direct_dirty_ && damage_pending_ && !damage_present()) {
            ESP_LOGW(TAG, "monitor damage present failed");
        }
        snapshot_front_to_canvas();
        monitor_direct_ = false;
    }
    overlay_active_ = true;
    monitor_direct_dirty_ = false;
    monitor_direct_first_us_ = 0;
    monitor_direct_last_us_ = 0;
    monitor_canvas_dirty_ = true;
    PixelBuffer* canvas = pixel_buffer_create(DISPLAY_COLOR_FORMAT_RGB565, kLogicalWidth, kLogicalHeight);
    if (canvas == nullptr) return;
    gfx::Surface surface(canvas);
    surface.clear(kColorBackground);
    surface.fillRect(190, 70, 900, 580, kColorPanel);
    surface.drawRect(190, 70, 900, 580, kColorBorder);
    surface.drawRect(191, 71, 898, 578, kColorBorder);
    draw_centered(surface, kLogicalWidth / 2, 110, "SCREEN STREAMER", gfx::FONT_DISPLAY, kColorText, 4);
    surface.fillRect(250, 180, 780, 2, kColorAccent);
    draw_centered(surface, kLogicalWidth / 2, 230,
                  connected ? "USB CONNECTED" : "USB DISCONNECTED",
                  gfx::FONT_8X16, connected ? kColorText : kColorMuted, 2);
    draw_centered(surface, kLogicalWidth / 2, 290,
                  active ? "STREAMING" : "WAITING FOR PC",
                  gfx::FONT_8X16, active ? kColorAccent : kColorMuted, 2);
    draw_centered(surface, kLogicalWidth / 2, 390, "Swipe from the bottom-right corner to open this menu",
                  gfx::FONT_5X7, kColorMuted, 2);
    draw_centered(surface, kLogicalWidth / 2, 430, "Three-finger hold also exits",
                  gfx::FONT_5X7, kColorMuted, 2);
    draw_button(surface, kOverlayCloseX, kOverlayCloseY, kOverlayCloseW, kOverlayCloseH, "CLOSE",
                pressed_button == 1, kColorButton, kColorButtonPressed);
    draw_button(surface, kOverlayExitX, kOverlayExitY, kOverlayExitW, kOverlayExitH, "EXIT",
                pressed_button == 2, kColorExit, kColorExitPressed);
    present_canvas(canvas);
    pixel_buffer_free(canvas);
}

void StreamPanel::hide_overlay() {
    overlay_active_ = false;
}

int StreamPanel::overlay_button_at(int logical_x, int logical_y) {
    if (logical_x >= kOverlayCloseX && logical_x < kOverlayCloseX + kOverlayCloseW &&
        logical_y >= kOverlayCloseY && logical_y < kOverlayCloseY + kOverlayCloseH) {
        return 1;
    }
    if (logical_x >= kOverlayExitX && logical_x < kOverlayExitX + kOverlayExitW &&
        logical_y >= kOverlayExitY && logical_y < kOverlayExitY + kOverlayExitH) {
        return 2;
    }
    return 0;
}

void StreamPanel::set_brightness_percent(int percent) {
    brightness_percent_ = std::clamp(percent, 0, 100);
    if (!power_ || backlight_ == nullptr) return;
    const uint8_t min = backlight_get_min_brightness(backlight_);
    const uint8_t max = backlight_get_max_brightness(backlight_);
    const int raw = brightness_percent_ == 0
        ? min
        : static_cast<int>(min) + (static_cast<int>(max) - min) * brightness_percent_ / 100;
    backlight_set_brightness(backlight_, static_cast<uint8_t>(std::clamp(raw, static_cast<int>(min), static_cast<int>(max))));
}
