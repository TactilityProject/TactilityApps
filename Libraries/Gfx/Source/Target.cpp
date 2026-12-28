// SPDX-License-Identifier: Apache-2.0
#include <gfx/Target.h>

#include "ColorUtils.h"

#include <tactility/device.h>
#include <tactility/error.h>
#include <tactility/log.h>
#include <tactility/memory.h>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <soc/soc_caps.h>
#endif

#if defined(ESP_PLATFORM) && defined(SOC_PPA_SUPPORTED) && SOC_PPA_SUPPORTED
#include <driver/ppa.h>
#define GFX_HAS_PPA 1
#else
#define GFX_HAS_PPA 0
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gfx {

namespace {

constexpr auto* TAG = "gfx";

/** Scratch space for one band. Small enough for an ESP32 without PSRAM, big enough for few bands. */
constexpr std::size_t BAND_BUDGET_BYTES = 32 * 1024;

/** Only use a full-frame buffer when it leaves at least this much room for the rest of the app. */
constexpr std::size_t FULL_FRAME_HEADROOM = 2;

#ifdef ESP_PLATFORM
int64_t nowUs() {
    return esp_timer_get_time();
}
#else
int64_t nowUs() {
    return 0;
}
#endif

/** Blends two RGB565 pixels; weight is 0 (a) .. 256 (b). */
uint16_t blend565(uint16_t a, uint16_t b, int weight) {
    const int inverse = 256 - weight;
    const int r = ((((a >> 11) & 0x1F) * inverse) + (((b >> 11) & 0x1F) * weight)) >> 8;
    const int g = ((((a >> 5) & 0x3F) * inverse) + (((b >> 5) & 0x3F) * weight)) >> 8;
    const int bl = (((a & 0x1F) * inverse) + ((b & 0x1F) * weight)) >> 8;
    return static_cast<uint16_t>((r << 11) | (g << 5) | bl);
}

uint16_t sampleBilinear(
    const uint16_t* source,
    int sourceStride,
    int sourceWidth,
    int sourceHeight,
    float x,
    float y,
    enum DisplayColorFormat format
) {
    if (x < 0.0f) x = 0.0f;
    if (y < 0.0f) y = 0.0f;
    if (x > static_cast<float>(sourceWidth - 1)) x = static_cast<float>(sourceWidth - 1);
    if (y > static_cast<float>(sourceHeight - 1)) y = static_cast<float>(sourceHeight - 1);

    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = x0 < sourceWidth - 1 ? x0 + 1 : x0;
    const int y1 = y0 < sourceHeight - 1 ? y0 + 1 : y0;
    const int wx = static_cast<int>((x - static_cast<float>(x0)) * 256.0f);
    const int wy = static_cast<int>((y - static_cast<float>(y0)) * 256.0f);

    const uint16_t* row0 = source + static_cast<std::size_t>(y0) * sourceStride;
    const uint16_t* row1 = source + static_cast<std::size_t>(y1) * sourceStride;
    const uint16_t top = blend565(
        detail::decode565(format, row0[x0]),
        detail::decode565(format, row0[x1]),
        wx
    );
    const uint16_t bottom = blend565(
        detail::decode565(format, row1[x0]),
        detail::decode565(format, row1[x1]),
        wx
    );
    return detail::encode565(format, blend565(top, bottom, wy));
}

/** Whether two width/height ratios are close enough that stretching is not noticeable. */
bool aspectsMatch(int width_a, int height_a, int width_b, int height_b) {
    if (width_a <= 0 || height_a <= 0 || width_b <= 0 || height_b <= 0) {
        return false;
    }
    const int64_t lhs = static_cast<int64_t>(width_a) * height_b;
    const int64_t rhs = static_cast<int64_t>(width_b) * height_a;
    const int64_t difference = lhs > rhs ? lhs - rhs : rhs - lhs;
    return difference * 100 <= rhs * 2; // within 2%
}

} // namespace

Target::Target(struct Device* display) : display_(display) {
    if (display_ == nullptr) {
        return;
    }

    if (device_get(display_) != ERROR_NONE) {
        display_ = nullptr;
        return;
    }

    if (!setup()) {
        LOG_E(TAG, "Display can't be used for direct rendering");
    }
}

Target::~Target() {
    release();
    if (display_ != nullptr) {
        device_put(display_);
    }
}

void Target::release() {
    if (flip_buffers_[0] != nullptr) {
        pixel_buffer_free(flip_buffers_[0]);
        flip_buffers_[0] = nullptr;
    }
    if (flip_buffers_[1] != nullptr) {
        pixel_buffer_free(flip_buffers_[1]);
        flip_buffers_[1] = nullptr;
    }
    if (frame_buffer_ != nullptr) {
        pixel_buffer_free(frame_buffer_);
        frame_buffer_ = nullptr;
    }
    if (band_buffer_ != nullptr) {
        pixel_buffer_free(band_buffer_);
        band_buffer_ = nullptr;
    }
    if (staging_ != nullptr) {
        memory_free(staging_);
        staging_ = nullptr;
        staging_capacity_ = 0;
    }
#if GFX_HAS_PPA
    if (ppa_client_ != nullptr) {
        ppa_unregister_client(static_cast<ppa_client_handle_t>(ppa_client_));
        ppa_client_ = nullptr;
    }
#endif
    if (source_buffer_ != nullptr) {
        pixel_buffer_free(source_buffer_);
        source_buffer_ = nullptr;
    }
    if (output_buffer_ != nullptr) {
        pixel_buffer_free(output_buffer_);
        output_buffer_ = nullptr;
    }

    software_transform_ = false;
    software_banded_ = false;
    software_band_rows_ = 0;
    using_hw_output_ = false;
    back_index_ = 0;
    present_full_ = false;
    transform_ = {};
    dirty_.clear();
    previous_dirty_.clear();
    flip_has_previous_ = false;
    first_frame_ = true;
    info_.mode = RenderMode::None;
    info_.hardwareFrameBuffer = false;
}

bool Target::setup() {
    info_.width = display_get_resolution_x(display_);
    info_.height = display_get_resolution_y(display_);
    info_.format = display_get_color_format(display_);
    info_.slowRefresh = display_has_capability(display_, DISPLAY_CAPABILITY_SLOW_REFRESH);
    info_.fullFrameRequired = info_.format == DISPLAY_COLOR_FORMAT_MONOCHROME
        || display_has_capability(display_, DISPLAY_CAPABILITY_REQUIRES_FULL_FRAME);
    info_.bandHeight = info_.height;

    if (info_.width <= 0 || info_.height <= 0) {
        return false;
    }

    info_.frameWidth = info_.width;
    info_.frameHeight = info_.height;

    if (display_get_frame_buffer_count(display_) >= 2 && setupFlip()) {
        return true;
    }

    if (info_.fullFrameRequired) {
        return setupFullFrame(true);
    }

    if (setupFullFrame(false)) {
        return true;
    }

    return setupBanded();
}

bool Target::setupFlip() {
    void* first = nullptr;
    void* second = nullptr;
    display_get_frame_buffer(display_, 0, &first);
    display_get_frame_buffer(display_, 1, &second);
    if (first == nullptr || second == nullptr) {
        return false;
    }

    flip_buffers_[0] = pixel_buffer_wrap(first, info_.format, info_.width, info_.height, 0);
    flip_buffers_[1] = pixel_buffer_wrap(second, info_.format, info_.width, info_.height, 0);
    if (flip_buffers_[0] == nullptr || flip_buffers_[1] == nullptr) {
        return false;
    }

    // The buffers hold whatever the previous owner left behind, and a callback only clears the
    // regions it draws into, so start both from black.
    for (auto* buffer : flip_buffers_) {
        pixel_buffer_clear(buffer);
        pixel_buffer_msync(buffer, 0, 0, info_.width, info_.height);
    }

    back_index_ = 0;
    info_.hardwareFrameBuffer = true;
    info_.mode = RenderMode::Flip;
    LOG_I(TAG, "Rendering %dx%d by flipping hardware frame buffers", info_.width, info_.height);
    return true;
}

bool Target::setupFullFrame(bool required) {
    const std::size_t stride = pixel_buffer_row_stride_bytes(info_.format, info_.width);
    const std::size_t frame_bytes = stride * static_cast<std::size_t>(info_.height);

    // Displays that require full frames get external RAM, the others need DMA-capable memory
    const bool external_ram = display_has_capability(display_, DISPLAY_CAPABILITY_REQUIRES_FULL_FRAME);

#ifdef ESP_PLATFORM
    if (!required) {
        // malloc-cap failures are the real test, but this keeps a frame from eating the whole heap
        const uint32_t caps = external_ram ? MALLOC_CAP_DEFAULT : MALLOC_CAP_DMA;
        if (frame_bytes * FULL_FRAME_HEADROOM > heap_caps_get_largest_free_block(caps)) {
            return false;
        }
    }
#else
    (void)required;
    (void)frame_bytes;
#endif

    const MemoryPolicy policy = external_ram
        ? MemoryPolicy { 0, MEMORY_CAPABILITY_EXTERNAL, 64 }
        : MemoryPolicy { MEMORY_CAPABILITY_DMA, MEMORY_CAPABILITY_EXTERNAL, 64 };

    frame_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, info_.height, &policy);
    if (frame_buffer_ == nullptr) {
        return false;
    }

    // Dirty rectangles are presented tightly packed (see presentDirty()), which needs a staging
    // buffer. Small panels' drivers copy the data anyway, so this is only CPU work there; for
    // panels that drive only the region they're given, a tight rectangle is much cheaper than
    // whole rows.
    if (!info_.fullFrameRequired) {
        staging_capacity_ = BAND_BUDGET_BYTES;
        const MemoryPolicy staging_policy { MEMORY_CAPABILITY_INTERNAL | MEMORY_CAPABILITY_DMA, 0, 64 };
        staging_ = static_cast<uint8_t*>(memory_alloc_with_policy(staging_capacity_, &staging_policy));
        if (staging_ == nullptr) {
            staging_capacity_ = 0;
        }
    }

    present_full_ = info_.fullFrameRequired;
    info_.mode = RenderMode::FullFrame;
    LOG_I(TAG, "Rendering %dx%d from a full-frame buffer", info_.width, info_.height);
    return true;
}

bool Target::setupBanded() {
    const std::size_t stride = pixel_buffer_row_stride_bytes(info_.format, info_.width);
    if (stride == 0) {
        return false;
    }

    int rows = static_cast<int>(BAND_BUDGET_BYTES / stride);
    rows = std::max(rows, 1);
    rows = std::min(rows, info_.height);

    // Spread the rows over the bands evenly, so the last band isn't a sliver
    const int bands = (info_.height + rows - 1) / rows;
    rows = (info_.height + bands - 1) / bands;

    // Bands are small and go straight to DMA, so keep them in internal memory: on ESP32-class
    // chips PSRAM can't be used for SPI DMA at all.
    const MemoryPolicy policy { MEMORY_CAPABILITY_INTERNAL | MEMORY_CAPABILITY_DMA, 0, 64 };
    band_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, rows, &policy);
    if (band_buffer_ == nullptr) {
        // Last resort: some chips can DMA from external memory and have little internal RAM free
        const MemoryPolicy external { MEMORY_CAPABILITY_DMA, MEMORY_CAPABILITY_EXTERNAL, 64 };
        band_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, rows, &external);
    }
    if (band_buffer_ == nullptr) {
        return false;
    }

    info_.bandHeight = rows;
    info_.mode = RenderMode::Banded;
    LOG_I(TAG, "Rendering %dx%d in %d bands of %d rows", info_.width, info_.height, bands, rows);
    return true;
}

Rect Target::clampRect(const Rect& rect) const {
    Rect result = rect;
    result.x0 = std::max(result.x0, 0);
    result.y0 = std::max(result.y0, 0);
    result.x1 = std::min(result.x1, info_.width);
    result.y1 = std::min(result.y1, info_.height);
    return result;
}

void Target::copyRect(struct PixelBuffer* dst, struct PixelBuffer* src, const Rect& rect) {
    if (info_.format == DISPLAY_COLOR_FORMAT_MONOCHROME) {
        // Bit-packed rows: let the module deal with the packing
        pixel_buffer_blit(
            dst, rect.x0, rect.y0,
            src, rect.x0, rect.y0,
            rect.width(), rect.height(),
            PIXEL_BUFFER_CONVERSION_EXACT_BLACK
        );
        return;
    }

    const std::size_t bytes_per_pixel = pixel_buffer_row_stride_bytes(info_.format, 1);
    const std::size_t stride = pixel_buffer_get_stride_bytes(src);
    const auto* src_data = static_cast<const uint8_t*>(pixel_buffer_get_data(src));
    auto* dst_data = static_cast<uint8_t*>(pixel_buffer_get_data(dst));

    const std::size_t row_bytes = static_cast<std::size_t>(rect.width()) * bytes_per_pixel;
    const std::size_t x_offset = static_cast<std::size_t>(rect.x0) * bytes_per_pixel;
    const std::size_t y_offset = static_cast<std::size_t>(rect.y0) * stride;

    if (rect.x0 == 0 && rect.x1 == info_.width) {
        // Full-width: one memcpy instead of one per row
        memcpy(dst_data + y_offset, src_data + y_offset, row_bytes * static_cast<std::size_t>(rect.height()));
        return;
    }

    for (int row = 0; row < rect.height(); row++) {
        const std::size_t offset = y_offset + static_cast<std::size_t>(row) * stride + x_offset;
        memcpy(dst_data + offset, src_data + offset, row_bytes);
    }
}

void Target::updateStats(bool whole_frame) {
    if (whole_frame) {
        stats_.dirtyRects = 1;
        stats_.dirtyPixels = info_.width * info_.height;
        return;
    }

    stats_.dirtyRects = 0;
    stats_.dirtyPixels = 0;
    for (int i = 0; i < dirty_.count(); i++) {
        const Rect rect = clampRect(dirty_.at(i));
        if (rect.empty()) {
            continue;
        }
        stats_.dirtyRects++;
        stats_.dirtyPixels += rect.width() * rect.height();
    }
}

error_t Target::refresh() {
    if (!valid()) {
        return ERROR_INVALID_STATE;
    }
    return display_refresh(display_);
}

void Target::presentDirty(struct PixelBuffer* buffer) {
    const std::size_t bytes_per_pixel = pixel_buffer_row_stride_bytes(info_.format, 1);
    const std::size_t stride = pixel_buffer_get_stride_bytes(buffer);
    const auto* data = static_cast<const uint8_t*>(pixel_buffer_get_data(buffer));

    for (int i = 0; i < dirty_.count(); i++) {
        const Rect rect = clampRect(dirty_.at(i));
        if (rect.empty()) {
            continue;
        }

        const std::size_t row_bytes = static_cast<std::size_t>(rect.width()) * bytes_per_pixel;

        if (staging_ == nullptr || row_bytes > staging_capacity_) {
            // No staging buffer: present whole rows. Drivers assume the pixels for the rectangle
            // are tightly packed, so a column range of a full-width buffer can't be passed on.
            pixel_buffer_msync(buffer, 0, rect.y0, info_.width, rect.height());
            display_draw_bitmap(display_, 0, rect.y0, info_.width, rect.y1, data + static_cast<std::size_t>(rect.y0) * stride);
            continue;
        }

        const std::size_t x_offset = static_cast<std::size_t>(rect.x0) * bytes_per_pixel;
        const int rows_per_chunk = static_cast<int>(std::max<std::size_t>(staging_capacity_ / row_bytes, 1));

        for (int y = rect.y0; y < rect.y1; y += rows_per_chunk) {
            const int rows = std::min(rows_per_chunk, rect.y1 - y);

            // Pack the rows tightly, because draw_bitmap() has no stride parameter
            for (int row = 0; row < rows; row++) {
                memcpy(
                    staging_ + static_cast<std::size_t>(row) * row_bytes,
                    data + static_cast<std::size_t>(y + row) * stride + x_offset,
                    row_bytes
                );
            }

            display_draw_bitmap(display_, rect.x0, y, rect.x1, y + rows, staging_);
        }
    }
}

bool Target::set_transform(const Transform& transform) {
    if (!valid() || info_.mode == RenderMode::Transform) {
        return false;
    }
    if (transform.width <= 0 || transform.height <= 0) {
        return false;
    }

    const int rotation = ((transform.rotation % 360) + 360) % 360;
    if (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270) {
        return false;
    }

    // Asking for the native size and orientation means there is nothing to transform
    if (rotation == 0 && transform.width == info_.width && transform.height == info_.height) {
        info_.frameWidth = transform.width;
        info_.frameHeight = transform.height;
        return true;
    }

    transform_ = transform;
    transform_.rotation = rotation;

    if (transform_.preserveAspect) {
        const bool sideways = rotation == 90 || rotation == 270;
        const int source_display_width = sideways ? transform.height : transform.width;
        const int source_display_height = sideways ? transform.width : transform.height;
        // The PPA path fills the panel. Letterbox with the software scaler when the shapes would
        // otherwise be stretched (e.g. 16:9 art on a 4:3 T-Deck panel).
        if (!aspectsMatch(source_display_width, source_display_height, info_.width, info_.height)) {
            return setupSoftwareTransform();
        }
    }

#if GFX_HAS_PPA
    if (info_.format != DISPLAY_COLOR_FORMAT_RGB565) {
        // The PPA path only handles native RGB565. The software scaler takes every 16-bit format.
        return setupSoftwareTransform();
    }

    const MemoryPolicy source_policy { 0, MEMORY_CAPABILITY_EXTERNAL, 64 };
    source_buffer_ = pixel_buffer_create_with_policy(info_.format, transform.width, transform.height, &source_policy);
    if (source_buffer_ == nullptr) {
        return false;
    }

    // Prefer writing the scaler's output straight into a panel frame buffer (no copy, no tearing);
    // otherwise keep a native-size buffer and hand that to draw_bitmap.
    if (flip_buffers_[0] == nullptr) {
        output_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, info_.height, &source_policy);
        if (output_buffer_ == nullptr) {
            pixel_buffer_free(source_buffer_);
            source_buffer_ = nullptr;
            return false;
        }
    }

    ppa_client_config_t client_config = {
        .oper_type = PPA_OPERATION_SRM,
        .max_pending_trans_num = 1,
        .data_burst_length = PPA_DATA_BURST_LENGTH_128,
        .flags = { .allow_pd = 0 },
    };
    ppa_client_handle_t client = nullptr;
    if (ppa_register_client(&client_config, &client) != ESP_OK) {
        LOG_E(TAG, "Failed to register the PPA client");
        if (source_buffer_ != nullptr) {
            pixel_buffer_free(source_buffer_);
            source_buffer_ = nullptr;
        }
        if (output_buffer_ != nullptr) {
            pixel_buffer_free(output_buffer_);
            output_buffer_ = nullptr;
        }
        return setupSoftwareTransform();
    }
    ppa_client_ = client;

    software_transform_ = false;
    using_hw_output_ = flip_buffers_[0] != nullptr;
    back_index_ = 0;
    info_.frameWidth = transform.width;
    info_.frameHeight = transform.height;
    info_.mode = RenderMode::Transform;

    LOG_I(TAG, "Rendering %dx%d rotated %d deg onto %dx%d",
        transform_.width, transform_.height, transform_.rotation, info_.width, info_.height);
    return true;
#else
    return setupSoftwareTransform();
#endif
}

bool Target::setupSoftwareTransform() {
    // Raw 16-bit pixels are copied as-is, so any RGB565-style format works: source and output
    // buffers use the same native format.
    if (pixel_buffer_row_stride_bytes(info_.format, 1) != 2) {
        LOG_W(TAG, "Software rotation/scaling needs a 16-bit display format");
        return false;
    }

    // The full-frame/banded buffers from setup() are not used in Transform mode. Detach them while
    // allocating the transform buffers, then release them so an S3 doesn't pay for both.
    PixelBuffer* oldFrame = frame_buffer_;
    PixelBuffer* oldBand = band_buffer_;
    PixelBuffer* oldOutput = output_buffer_;
    uint8_t* oldStaging = staging_;
    const std::size_t oldStagingCapacity = staging_capacity_;
    frame_buffer_ = nullptr;
    band_buffer_ = nullptr;
    output_buffer_ = nullptr;
    staging_ = nullptr;
    staging_capacity_ = 0;

    const MemoryPolicy policy { 0, MEMORY_CAPABILITY_EXTERNAL, 64 };
    source_buffer_ = pixel_buffer_create_with_policy(info_.format, transform_.width, transform_.height, &policy);
    if (source_buffer_ == nullptr) {
        source_buffer_ = pixel_buffer_create(info_.format, transform_.width, transform_.height);
    }
    if (source_buffer_ == nullptr) {
        frame_buffer_ = oldFrame;
        band_buffer_ = oldBand;
        output_buffer_ = oldOutput;
        staging_ = oldStaging;
        staging_capacity_ = oldStagingCapacity;
        return false;
    }

    // The scaled output is handed to the display driver, which on SPI panels often cannot DMA from
    // PSRAM. Scale into a small internal DMA band and present band by band, like setupBanded().
    // Displays that require whole-frame updates must skip bands and use the full output buffer.
    const std::size_t stride = pixel_buffer_row_stride_bytes(info_.format, info_.width);
    int rows = stride > 0 ? static_cast<int>(BAND_BUDGET_BYTES / stride) : 0;
    rows = std::max(rows, 1);
    rows = std::min(rows, info_.height);
    if (!info_.fullFrameRequired) {
        const MemoryPolicy band_policy { MEMORY_CAPABILITY_INTERNAL | MEMORY_CAPABILITY_DMA, 0, 64 };
        band_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, rows, &band_policy);
        // An ESP32 rarely has a large block of internal DMA memory left
        while (band_buffer_ == nullptr && rows > 8) {
            rows /= 2;
            band_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, rows, &band_policy);
        }
        if (band_buffer_ != nullptr) {
            software_banded_ = true;
            software_band_rows_ = rows;
        }
    }
    if (!software_banded_) {
        // Full-frame output in external RAM: required by some panels and the fallback when a DMA
        // band could not be allocated.
        output_buffer_ = pixel_buffer_create_with_policy(info_.format, info_.width, info_.height, &policy);
        if (output_buffer_ == nullptr) {
            output_buffer_ = pixel_buffer_create(info_.format, info_.width, info_.height);
        }
        if (output_buffer_ == nullptr) {
            pixel_buffer_free(source_buffer_);
            source_buffer_ = nullptr;
            frame_buffer_ = oldFrame;
            band_buffer_ = oldBand;
            output_buffer_ = oldOutput;
            staging_ = oldStaging;
            staging_capacity_ = oldStagingCapacity;
            return false;
        }
    }

    if (oldFrame != nullptr) {
        pixel_buffer_free(oldFrame);
    }
    if (oldBand != nullptr) {
        pixel_buffer_free(oldBand);
    }
    if (oldOutput != nullptr) {
        pixel_buffer_free(oldOutput);
    }
    if (oldStaging != nullptr) {
        memory_free(oldStaging);
    }

    computeSoftwareTransformRect();

    software_transform_ = true;
    using_hw_output_ = false;
    info_.frameWidth = transform_.width;
    info_.frameHeight = transform_.height;
    info_.mode = RenderMode::Transform;

    LOG_I(TAG, "Rendering %dx%d rotated %d deg onto %dx%d with a software scaler (%d-row bands, %dx%d at %d,%d)",
        transform_.width, transform_.height, transform_.rotation, info_.width, info_.height,
        software_banded_ ? software_band_rows_ : info_.height,
        software_dst_w_, software_dst_h_, software_dst_x_, software_dst_y_);
    return true;
}

Rect Target::get_frame_rect() const {
    if (software_transform_) {
        return {
            software_dst_x_,
            software_dst_y_,
            software_dst_x_ + software_dst_w_,
            software_dst_y_ + software_dst_h_,
        };
    }
    return { 0, 0, info_.width, info_.height };
}

void Target::computeSoftwareTransformRect() {
    const int output_width = info_.width;
    const int output_height = info_.height;
    const bool sideways = transform_.rotation == 90 || transform_.rotation == 270;
    const int content_width = sideways ? transform_.height : transform_.width;
    const int content_height = sideways ? transform_.width : transform_.height;

    software_dst_x_ = 0;
    software_dst_y_ = 0;
    software_dst_w_ = output_width;
    software_dst_h_ = output_height;

    if (!transform_.preserveAspect ||
        aspectsMatch(content_width, content_height, output_width, output_height)) {
        return;
    }

    if (static_cast<int64_t>(content_width) * output_height >=
        static_cast<int64_t>(output_width) * content_height) {
        // The content is relatively wider than the panel: fill the width, bar the top/bottom.
        software_dst_w_ = output_width;
        software_dst_h_ = static_cast<int>(
            static_cast<int64_t>(output_width) * content_height / content_width
        );
    } else {
        software_dst_h_ = output_height;
        software_dst_w_ = static_cast<int>(
            static_cast<int64_t>(output_height) * content_width / content_height
        );
    }

    software_dst_w_ = std::clamp(software_dst_w_, 1, output_width);
    software_dst_h_ = std::clamp(software_dst_h_, 1, output_height);
    software_dst_x_ = (output_width - software_dst_w_) / 2;
    software_dst_y_ = (output_height - software_dst_h_) / 2;
}

void Target::presentSoftwareTransformRegion(struct PixelBuffer* output, int startY, int rows) {
    const int source_width = transform_.width;
    const int source_height = transform_.height;
    const int output_width = info_.width;
    const int output_height = info_.height;
    const int dst_x = software_dst_x_;
    const int dst_y = software_dst_y_;
    const int dst_w = software_dst_w_;
    const int dst_h = software_dst_h_;
    const int dst_right = dst_x + dst_w;
    const int dst_bottom = dst_y + dst_h;

    const int source_stride = static_cast<int>(pixel_buffer_get_stride_bytes(source_buffer_) / 2);
    const int output_stride = static_cast<int>(pixel_buffer_get_stride_bytes(output) / 2);
    const auto* source = static_cast<const uint16_t*>(pixel_buffer_get_data(source_buffer_));
    auto* destination = static_cast<uint16_t*>(pixel_buffer_get_data(output));

    const bool full_panel = dst_x == 0 && dst_y == 0 && dst_w == output_width && dst_h == output_height;

    if (!full_panel) {
        // The band buffer is reused, so the letterbox/pillarbox area must be repainted every frame.
        for (int localY = 0; localY < rows; localY++) {
            const int y = startY + localY;
            auto* row = destination + static_cast<std::size_t>(localY) * output_stride;
            if (y < dst_y || y >= dst_bottom) {
                std::memset(row, 0, static_cast<std::size_t>(output_width) * 2);
            } else {
                if (dst_x > 0) {
                    std::memset(row, 0, static_cast<std::size_t>(dst_x) * 2);
                }
                const int right = output_width - dst_right;
                if (right > 0) {
                    std::memset(row + dst_right, 0, static_cast<std::size_t>(right) * 2);
                }
            }
        }
    }

    const float scale_x = static_cast<float>(source_width) / static_cast<float>(dst_w);
    const float scale_y = static_cast<float>(source_height) / static_cast<float>(dst_h);

    if (transform_.smooth) {
        for (int localY = 0; localY < rows; localY++) {
            const int y = startY + localY;
            if (y < dst_y || y >= dst_bottom) {
                continue;
            }
            const float ly = static_cast<float>(y - dst_y);
            auto* row = destination + static_cast<std::size_t>(localY) * output_stride + dst_x;
            for (int x = dst_x; x < dst_right; x++) {
                const float lx = static_cast<float>(x - dst_x);
                float sourceX;
                float sourceY;
                switch (transform_.rotation) {
                    case 90:
                        sourceX = (static_cast<float>(dst_h) - 0.5f - ly) *
                                      static_cast<float>(source_width) / static_cast<float>(dst_h) - 0.5f;
                        sourceY = (lx + 0.5f) * static_cast<float>(source_height) / static_cast<float>(dst_w) - 0.5f;
                        break;
                    case 180:
                        sourceX = (static_cast<float>(dst_w) - 0.5f - lx) * scale_x - 0.5f;
                        sourceY = (static_cast<float>(dst_h) - 0.5f - ly) * scale_y - 0.5f;
                        break;
                    case 270:
                        sourceX = (ly + 0.5f) * static_cast<float>(source_width) / static_cast<float>(dst_h) - 0.5f;
                        sourceY = (static_cast<float>(dst_w) - 0.5f - lx) *
                                      static_cast<float>(source_height) / static_cast<float>(dst_w) - 0.5f;
                        break;
                    default:
                        sourceX = (lx + 0.5f) * scale_x - 0.5f;
                        sourceY = (ly + 0.5f) * scale_y - 0.5f;
                        break;
                }
                row[x - dst_x] = sampleBilinear(source, source_stride, source_width, source_height, sourceX, sourceY, info_.format);
            }
        }
        return;
    }

    switch (transform_.rotation) {
        case 90:
            for (int localY = 0; localY < rows; localY++) {
                const int y = startY + localY;
                if (y < dst_y || y >= dst_bottom) {
                    continue;
                }
                const int source_x = (dst_h - 1 - (y - dst_y)) * source_width / dst_h;
                auto* row = destination + static_cast<std::size_t>(localY) * output_stride + dst_x;
                for (int x = dst_x; x < dst_right; x++) {
                    const int source_y = (x - dst_x) * source_height / dst_w;
                    row[x - dst_x] = source[static_cast<std::size_t>(source_y) * source_stride + source_x];
                }
            }
            break;
        case 180:
            for (int localY = 0; localY < rows; localY++) {
                const int y = startY + localY;
                if (y < dst_y || y >= dst_bottom) {
                    continue;
                }
                const int source_y = (dst_h - 1 - (y - dst_y)) * source_height / dst_h;
                auto* row = destination + static_cast<std::size_t>(localY) * output_stride + dst_x;
                const auto* source_row = source + static_cast<std::size_t>(source_y) * source_stride;
                for (int x = dst_x; x < dst_right; x++) {
                    const int source_x = (dst_w - 1 - (x - dst_x)) * source_width / dst_w;
                    row[x - dst_x] = source_row[source_x];
                }
            }
            break;
        case 270:
            for (int localY = 0; localY < rows; localY++) {
                const int y = startY + localY;
                if (y < dst_y || y >= dst_bottom) {
                    continue;
                }
                const int source_x = (y - dst_y) * source_width / dst_h;
                auto* row = destination + static_cast<std::size_t>(localY) * output_stride + dst_x;
                for (int x = dst_x; x < dst_right; x++) {
                    const int source_y = (dst_w - 1 - (x - dst_x)) * source_height / dst_w;
                    row[x - dst_x] = source[static_cast<std::size_t>(source_y) * source_stride + source_x];
                }
            }
            break;
        default:
            for (int localY = 0; localY < rows; localY++) {
                const int y = startY + localY;
                if (y < dst_y || y >= dst_bottom) {
                    continue;
                }
                const int source_y = (y - dst_y) * source_height / dst_h;
                auto* row = destination + static_cast<std::size_t>(localY) * output_stride + dst_x;
                const auto* source_row = source + static_cast<std::size_t>(source_y) * source_stride;
                for (int x = dst_x; x < dst_right; x++) {
                    row[x - dst_x] = source_row[(x - dst_x) * source_width / dst_w];
                }
            }
            break;
    }
}

void Target::presentTransformed(struct PixelBuffer* output) {
    if (software_transform_) {
        presentSoftwareTransformRegion(output, 0, info_.height);
        return;
    }
#if GFX_HAS_PPA
    const int32_t in_w = transform_.width;
    const int32_t in_h = transform_.height;
    const int32_t out_w = info_.width;
    const int32_t out_h = info_.height;

    float scale_x;
    float scale_y;
    ppa_srm_rotation_angle_t angle = PPA_SRM_ROTATION_ANGLE_0;

    // The PPA scales first, then rotates. A quarter turn means the scaled width becomes the
    // output's height (see Doom's 320x200 -> 720x1280 path for the same mapping).
    switch (transform_.rotation) {
        case 90:
            scale_x = static_cast<float>(out_h) / static_cast<float>(in_w);
            scale_y = static_cast<float>(out_w) / static_cast<float>(in_h);
            angle = PPA_SRM_ROTATION_ANGLE_90;
            break;
        case 180:
            scale_x = static_cast<float>(out_w) / static_cast<float>(in_w);
            scale_y = static_cast<float>(out_h) / static_cast<float>(in_h);
            angle = PPA_SRM_ROTATION_ANGLE_180;
            break;
        case 270:
            scale_x = static_cast<float>(out_h) / static_cast<float>(in_w);
            scale_y = static_cast<float>(out_w) / static_cast<float>(in_h);
            angle = PPA_SRM_ROTATION_ANGLE_270;
            break;
        default:
            scale_x = static_cast<float>(out_w) / static_cast<float>(in_w);
            scale_y = static_cast<float>(out_h) / static_cast<float>(in_h);
            break;
    }

    ppa_srm_oper_config_t config = {
        .in = {
            .buffer = pixel_buffer_get_data(source_buffer_),
            .pic_w = static_cast<uint32_t>(in_w),
            .pic_h = static_cast<uint32_t>(in_h),
            .block_w = static_cast<uint32_t>(in_w),
            .block_h = static_cast<uint32_t>(in_h),
            .block_offset_x = 0,
            .block_offset_y = 0,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
            .yuv_range = PPA_COLOR_RANGE_LIMIT,
            .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601,
        },
        .out = {
            .buffer = pixel_buffer_get_data(output),
            // The PPA only accepts whole cache lines. Owned pixel buffers are padded to 64 bytes.
            .buffer_size = using_hw_output_
                ? static_cast<uint32_t>(out_w * out_h * 2)
                : static_cast<uint32_t>((out_w * out_h * 2 + 63) & ~63),
            .pic_w = static_cast<uint32_t>(out_w),
            .pic_h = static_cast<uint32_t>(out_h),
            .block_offset_x = 0,
            .block_offset_y = 0,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
            .yuv_range = PPA_COLOR_RANGE_LIMIT,
            .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601,
        },
        .rotation_angle = angle,
        .scale_x = scale_x,
        .scale_y = scale_y,
        .mirror_x = false,
        .mirror_y = false,
        .rgb_swap = false,
        .byte_swap = false,
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .alpha_fix_val = 0,
        .mode = PPA_TRANS_MODE_BLOCKING,
        .user_data = nullptr,
    };

    if (ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(ppa_client_), &config) != ESP_OK) {
        LOG_E(TAG, "PPA transfer failed");
    }
#else
    (void)output;
#endif
}

void Target::render(RenderCallback callback, void* context, Prepare prepare) {
    if (!valid() || callback == nullptr) {
        return;
    }

    switch (info_.mode) {
        case RenderMode::Flip: {
            struct PixelBuffer* back = flip_buffers_[back_index_];
            struct PixelBuffer* front = flip_buffers_[1 - back_index_];
            const bool copy_previous = prepare == Prepare::Preserve && flip_has_previous_;
            const int64_t t0 = nowUs();

            // The back buffer holds the frame from two frames ago. Only the regions the previous
            // frame touched differ between the two buffers, so copy just those forward instead of
            // the whole frame - on a 1280x720 panel that's the difference between ~2 MB and a
            // couple of polygon-sized rectangles per frame.
            if (copy_previous) {
                for (int i = 0; i < previous_dirty_.count(); i++) {
                    const Rect rect = clampRect(previous_dirty_.at(i));
                    if (rect.empty()) {
                        continue;
                    }
                    copyRect(back, front, rect);
                }
            }
            const int64_t t1 = nowUs();

            dirty_.clear();
            Surface surface(back, 0, info_.height, &dirty_);
            callback(surface, context);
            const int64_t t2 = nowUs();

            // Write back both the copied regions and the ones drawn this frame. Sync whole rows:
            // pixel_buffer_msync() only takes its one-call contiguous path for full-width ranges,
            // and a sub-rectangle would cost one esp_cache_msync() per row.
            if (copy_previous) {
                for (int i = 0; i < previous_dirty_.count(); i++) {
                    const Rect rect = clampRect(previous_dirty_.at(i));
                    if (!rect.empty()) {
                        pixel_buffer_msync(back, 0, rect.y0, info_.width, rect.height());
                    }
                }
            }
            for (int i = 0; i < dirty_.count(); i++) {
                const Rect rect = clampRect(dirty_.at(i));
                if (!rect.empty()) {
                    pixel_buffer_msync(back, 0, rect.y0, info_.width, rect.height());
                }
            }
            const int64_t t3 = nowUs();

            display_draw_bitmap(display_, 0, 0, info_.width, info_.height, pixel_buffer_get_data(back));
            const int64_t t4 = nowUs();

            back_index_ = 1 - back_index_;
            previous_dirty_ = dirty_;
            flip_has_previous_ = true;
            updateStats(false);            stats_.copyUs = static_cast<int>(t1 - t0);
            stats_.drawUs = static_cast<int>(t2 - t1);
            stats_.syncUs = static_cast<int>(t3 - t2);
            stats_.presentUs = static_cast<int>(t4 - t3);
            stats_.totalUs = static_cast<int>(t4 - t0);
            break;
        }

        case RenderMode::FullFrame: {
            dirty_.clear();

            const int64_t t0 = nowUs();
            Surface surface(frame_buffer_, 0, info_.height, &dirty_);
            callback(surface, context);
            const int64_t t1 = nowUs();

            // The first frame always goes out whole: the panel still shows whatever the previous
            // owner left, and the buffer starts black, so a dirty-region present would leave that
            // content on screen.
            const bool whole_frame = present_full_ || first_frame_;
            if (whole_frame) {
                pixel_buffer_msync(frame_buffer_, 0, 0, info_.width, info_.height);
                display_draw_bitmap(display_, 0, 0, info_.width, info_.height, pixel_buffer_get_data(frame_buffer_));
            } else {
                presentDirty(frame_buffer_);
            }
            first_frame_ = false;
            const int64_t t2 = nowUs();

            updateStats(whole_frame);
            stats_.drawUs = static_cast<int>(t1 - t0);
            stats_.presentUs = static_cast<int>(t2 - t1);
            stats_.totalUs = static_cast<int>(t2 - t0);
            break;
        }

        case RenderMode::Banded: {
            int64_t draw_total = 0;
            int64_t present_total = 0;

            for (int y = 0; y < info_.height; y += info_.bandHeight) {
                const int rows = std::min(info_.bandHeight, info_.height - y);

                pixel_buffer_clear(band_buffer_);
                dirty_.clear();

                const int64_t t0 = nowUs();
                Surface surface(band_buffer_, y, rows, &dirty_);
                callback(surface, context);
                const int64_t t1 = nowUs();

                // Whole band: draw_bitmap() has no stride, so a sub-rectangle of this buffer would
                // read past the end of each row. The band is only a few rows, so this is cheap.
                pixel_buffer_msync(band_buffer_, 0, 0, info_.width, rows);
                display_draw_bitmap(display_, 0, y, info_.width, y + rows, pixel_buffer_get_data(band_buffer_));
                const int64_t t2 = nowUs();

                draw_total += t1 - t0;
                present_total += t2 - t1;
            }

            updateStats(true);
            stats_.drawUs = static_cast<int>(draw_total);
            stats_.presentUs = static_cast<int>(present_total);
            stats_.totalUs = static_cast<int>(draw_total + present_total);
            break;
        }

        case RenderMode::Transform: {
            const int64_t t0 = nowUs();
            Surface surface(source_buffer_, 0, info_.frameHeight, nullptr);
            callback(surface, context);
            const int64_t t1 = nowUs();

            pixel_buffer_msync(source_buffer_, 0, 0, info_.frameWidth, info_.frameHeight);

            if (software_transform_ && software_banded_) {
                for (int y = 0; y < info_.height; y += software_band_rows_) {
                    const int rows = std::min(software_band_rows_, info_.height - y);
                    presentSoftwareTransformRegion(band_buffer_, y, rows);
                    pixel_buffer_msync(band_buffer_, 0, 0, info_.width, rows);
                    display_draw_bitmap(display_, 0, y, info_.width, y + rows, pixel_buffer_get_data(band_buffer_));
                }
            } else {
                struct PixelBuffer* output = using_hw_output_ ? flip_buffers_[back_index_] : output_buffer_;
                presentTransformed(output);
                pixel_buffer_msync(output, 0, 0, info_.width, info_.height);
                display_draw_bitmap(display_, 0, 0, info_.width, info_.height, pixel_buffer_get_data(output));
                if (using_hw_output_) {
                    back_index_ = 1 - back_index_;
                }
            }
            const int64_t t2 = nowUs();

            stats_.dirtyRects = 1;
            stats_.dirtyPixels = info_.frameWidth * info_.frameHeight;
            stats_.drawUs = static_cast<int>(t1 - t0);
            stats_.presentUs = static_cast<int>(t2 - t1);
            stats_.totalUs = static_cast<int>(t2 - t0);
            break;
        }

        case RenderMode::None:
            break;
    }
}

} // namespace gfx
