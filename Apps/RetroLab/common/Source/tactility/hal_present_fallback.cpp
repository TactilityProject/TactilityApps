// SPDX-License-Identifier: GPL-3.0-only
/* hal_present_fallback.cpp: part of the Retro Lab Tactility HAL. */
#include "hal_internal.h"

namespace retrolab_hal {

inline uint16_t fallbackEncode565(uint16_t color, enum DisplayColorFormat format) {
    switch (format) {
        case DISPLAY_COLOR_FORMAT_RGB565_SWAPPED:
            return static_cast<uint16_t>((color >> 8) | (color << 8));
        case DISPLAY_COLOR_FORMAT_BGR565: {
            return static_cast<uint16_t>((color & 0x07E0) | ((color & 0xF800) >> 11) | ((color & 0x001F) << 11));
        }
        case DISPLAY_COLOR_FORMAT_BGR565_SWAPPED: {
            const uint16_t bgr = static_cast<uint16_t>((color & 0x07E0) | ((color & 0xF800) >> 11) | ((color & 0x001F) << 11));
            return static_cast<uint16_t>((bgr >> 8) | (bgr << 8));
        }
        case DISPLAY_COLOR_FORMAT_RGB565:
        default:
            return color;
    }
}

inline uint16_t fallbackBlend565(uint16_t a, uint16_t b, int weight) {
    const int inverse = 256 - weight;
    const int r = ((((a >> 11) & 0x1F) * inverse) + (((b >> 11) & 0x1F) * weight)) >> 8;
    const int g = ((((a >> 5) & 0x3F) * inverse) + (((b >> 5) & 0x3F) * weight)) >> 8;
    const int bl = (((a & 0x1F) * inverse) + ((b & 0x1F) * weight)) >> 8;
    return static_cast<uint16_t>((r << 11) | (g << 5) | bl);
}

inline uint16_t fallbackSampleBilinear(const uint16_t* source, int sourceW, int sourceH, float x, float y) {
    if (x < 0.0f) x = 0.0f;
    if (y < 0.0f) y = 0.0f;
    if (x > static_cast<float>(sourceW - 1)) x = static_cast<float>(sourceW - 1);
    if (y > static_cast<float>(sourceH - 1)) y = static_cast<float>(sourceH - 1);
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = x0 < sourceW - 1 ? x0 + 1 : x0;
    const int y1 = y0 < sourceH - 1 ? y0 + 1 : y0;
    const int wx = static_cast<int>((x - static_cast<float>(x0)) * 256.0f);
    const int wy = static_cast<int>((y - static_cast<float>(y0)) * 256.0f);
    const uint16_t* row0 = source + static_cast<size_t>(y0) * sourceW;
    const uint16_t* row1 = source + static_cast<size_t>(y1) * sourceW;
    const uint16_t top = fallbackBlend565(row0[x0], row0[x1], wx);
    const uint16_t bottom = fallbackBlend565(row1[x0], row1[x1], wx);
    return fallbackBlend565(top, bottom, wy);
}

inline uint8_t fallbackLuma565(uint16_t color) {
    const uint32_t r5 = (color >> 11) & 0x1F;
    const uint32_t g6 = (color >> 5) & 0x3F;
    const uint32_t b5 = color & 0x1F;
    const uint32_t r8 = (r5 << 3) | (r5 >> 2);
    const uint32_t g8 = (g6 << 2) | (g6 >> 4);
    const uint32_t b8 = (b5 << 3) | (b5 >> 2);
    return static_cast<uint8_t>((299 * r8 + 587 * g8 + 114 * b8) / 1000);
}

inline void fallbackDecode565(uint16_t color, uint8_t& r, uint8_t& g, uint8_t& b) {
    const uint32_t r5 = (color >> 11) & 0x1F;
    const uint32_t g6 = (color >> 5) & 0x3F;
    const uint32_t b5 = color & 0x1F;
    r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
    g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
    b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

template <typename Writer>
void fallbackRenderScaled(uint8_t* data, size_t stride, int dstX0, int dstY0, int dstX1, int dstY1,
    bool smooth, bool swapAxes, const int* mapX, const int* mapY,
    const float* mapXF, const float* mapYF, Writer&& write) {
    const int srcW = gWidth;
    const int srcH = gHeight;
    const uint16_t* source = gFramebuffer;
    if (!smooth) {
        for (int y = dstY0; y < dstY1; y++) {
            uint8_t* row = data + static_cast<size_t>(y) * stride;
            if (!swapAxes) {
                const uint16_t* sourceRow = source + static_cast<size_t>(mapY[y]) * srcW;
                for (int x = dstX0; x < dstX1; x++) {
                    write(row, y, x, sourceRow[mapX[x]]);
                }
            } else {
                const int sourceX = mapY[y];
                for (int x = dstX0; x < dstX1; x++) {
                    write(row, y, x, source[static_cast<size_t>(mapX[x]) * srcW + sourceX]);
                }
            }
        }
    } else {
        for (int y = dstY0; y < dstY1; y++) {
            uint8_t* row = data + static_cast<size_t>(y) * stride;
            for (int x = dstX0; x < dstX1; x++) {
                const float fx = swapAxes ? mapYF[y] : mapXF[x];
                const float fy = swapAxes ? mapXF[x] : mapYF[y];
                write(row, y, x, fallbackSampleBilinear(source, srcW, srcH, fx, fy));
            }
        }
    }
}

void freeFallbackBuffers() {
    if (gFallbackOutput != nullptr) {
        pixel_buffer_free(gFallbackOutput);
        gFallbackOutput = nullptr;
    }
    delete[] gFallbackMapX;
    gFallbackMapX = nullptr;
    delete[] gFallbackMapY;
    gFallbackMapY = nullptr;
    delete[] gFallbackMapXF;
    gFallbackMapXF = nullptr;
    delete[] gFallbackMapYF;
    gFallbackMapYF = nullptr;
    gFallbackPanelW = 0;
    gFallbackPanelH = 0;
    gFallbackSmooth = false;
    gFallbackSwapAxes = false;
    gFallbackFrameCount = 0;
    gFallbackPresentTotalUs = 0;
}

void releaseFallbackResources() {
    freeFallbackBuffers();
    if (gFallbackDisplay != nullptr) {
        Device* display = gFallbackDisplay;
        gFallbackDisplay = nullptr;
        device_put(display);
    }
}

bool setupFallbackPresent(Device* display, int panelW, int panelH, enum DisplayColorFormat format, bool smooth) {
    if (display == nullptr || panelW <= 0 || panelH <= 0) {
        return false;
    }
    if (gVideoSmoothMode == 1) {
        smooth = true;
    } else if (gVideoSmoothMode == 2) {
        smooth = false;
    }
    const int rotation = panelW < panelH ? 1 : 0; // 90 degrees clockwise for portrait panels
    const int viewW = (rotation & 1) != 0 ? panelH : panelW;
    const int viewH = (rotation & 1) != 0 ? panelW : panelH;
    const int srcW = gWidth;
    const int srcH = gHeight;

    int fitW;
    int fitH;
    if (static_cast<int64_t>(srcW) * viewH >= static_cast<int64_t>(viewW) * srcH) {
        fitW = viewW;
        fitH = static_cast<int>(static_cast<int64_t>(viewW) * srcH / srcW);
    } else {
        fitH = viewH;
        fitW = static_cast<int>(static_cast<int64_t>(viewH) * srcW / srcH);
    }
    fitW = std::max(1, std::min(fitW, viewW));
    fitH = std::max(1, std::min(fitH, viewH));

    int dstW = fitW;
    int dstH = fitH;
    const int integerScale = std::min(viewW / srcW, viewH / srcH);
    if (integerScale >= 1) {
        const int intW = srcW * integerScale;
        const int intH = srcH * integerScale;
        // FIT fills the box; INTEGER and INTEGER+ use a crisp integer magnification.
        if (gVideoScaleMode != 0) {
            dstW = intW;
            dstH = intH;
        }
    }
    const int viewX = (viewW - dstW) / 2;
    const int viewY = (viewH - dstH) / 2;
    const gfx::Rect viewGameRect { viewX, viewY, viewX + dstW, viewY + dstH };
    const gfx::Rect panelGameRect = viewRectToPanel(viewGameRect, panelW, panelH, rotation);

    const MemoryPolicy outputPolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    gFallbackOutput = pixel_buffer_create_with_policy(format, panelW, panelH, &outputPolicy);
    if (gFallbackOutput == nullptr) {
        gFallbackOutput = pixel_buffer_create(format, panelW, panelH);
    }
    gFallbackMapX = new (std::nothrow) int[panelW];
    gFallbackMapY = new (std::nothrow) int[panelH];
    gFallbackMapXF = new (std::nothrow) float[panelW];
    gFallbackMapYF = new (std::nothrow) float[panelH];
    if (gFallbackOutput == nullptr || gFallbackMapX == nullptr || gFallbackMapY == nullptr ||
        gFallbackMapXF == nullptr || gFallbackMapYF == nullptr) {
        freeFallbackBuffers();
        return false;
    }

    const bool swapAxes = (rotation & 1) != 0;
    for (int px = panelGameRect.x0; px < panelGameRect.x1; px++) {
        if (!swapAxes) {
            const int vx = rotation == 2 ? panelW - 1 - px : px;
            const int local = std::clamp(vx - viewX, 0, dstW - 1);
            gFallbackMapX[px] = std::min(srcW - 1, local * srcW / dstW);
            gFallbackMapXF[px] = (static_cast<float>(local) + 0.5f) * static_cast<float>(srcW) / static_cast<float>(dstW) - 0.5f;
        } else {
            const int vy = rotation == 3 ? panelW - 1 - px : px;
            const int local = std::clamp(vy - viewY, 0, dstH - 1);
            gFallbackMapX[px] = std::min(srcH - 1, local * srcH / dstH);
            gFallbackMapXF[px] = (static_cast<float>(local) + 0.5f) * static_cast<float>(srcH) / static_cast<float>(dstH) - 0.5f;
        }
    }
    for (int py = panelGameRect.y0; py < panelGameRect.y1; py++) {
        if (!swapAxes) {
            const int vy = rotation == 2 ? panelH - 1 - py : py;
            const int local = std::clamp(vy - viewY, 0, dstH - 1);
            gFallbackMapY[py] = std::min(srcH - 1, local * srcH / dstH);
            gFallbackMapYF[py] = (static_cast<float>(local) + 0.5f) * static_cast<float>(srcH) / static_cast<float>(dstH) - 0.5f;
        } else {
            const int vx = rotation == 1 ? panelH - 1 - py : py;
            const int local = std::clamp(vx - viewX, 0, dstW - 1);
            gFallbackMapY[py] = std::min(srcW - 1, local * srcW / dstW);
            gFallbackMapYF[py] = (static_cast<float>(local) + 0.5f) * static_cast<float>(srcW) / static_cast<float>(dstW) - 0.5f;
        }
    }

    gFallbackPanelW = panelW;
    gFallbackPanelH = panelH;
    gFallbackFormat = format;
    gFallbackSmooth = smooth;
    gFallbackSwapAxes = swapAxes;
    gFallbackFrameCount = 0;
    gFallbackPresentTotalUs = 0;
    gFallbackDisplay = display;

    gRotationTurns = rotation;
    gPanelWidth = panelW;
    gPanelHeight = panelH;
    gViewWidth = viewW;
    gViewHeight = viewH;
    gPresentWidth = srcW;
    gPresentHeight = srcH;
    gFrameRect = panelGameRect;
    const TouchLayout panelLayout = computeTouchLayout(viewW, viewH, &viewGameRect);
    gTouchPanelOverlay = panelLayout.sideMargins && isRgb565Format(format);
    if (gTouchPanelOverlay) {
        applyTouchLayout(viewW, viewH, &viewGameRect);
    } else {
        applyTouchLayout(srcW, srcH, nullptr);
    }

    LOG_I(TAG, "Fallback present: frame %ux%u -> %dx%d at %d,%d on %dx%d (rotation %d, %s)",
          (unsigned)srcW, (unsigned)srcH, dstW, dstH, panelGameRect.x0, panelGameRect.y0, panelW, panelH,
          rotation, smooth ? "smooth" : "nearest");
    return true;
}

void presentFallbackFrame() {
    if (gFallbackDisplay == nullptr || gFallbackOutput == nullptr || gFramebuffer == nullptr) {
        return;
    }
    const uint64_t start = get_micros_since_boot();
    uint8_t* data = static_cast<uint8_t*>(pixel_buffer_get_data(gFallbackOutput));
    const size_t stride = pixel_buffer_get_stride_bytes(gFallbackOutput);
    std::memset(data, 0, stride * static_cast<size_t>(gFallbackPanelH));

    if (!gTouchPanelOverlay && gInput.touch != nullptr && gTouchOverlayVisible && gFrameView != nullptr) {
        gfx::Surface coreSurface(gFrameView);
        drawTouchOverlayAlpha(coreSurface, gTouchLayout, gInput.touchMask, gInput.touchExit);
    }

    const gfx::Rect rect = gFrameRect;
    switch (gFallbackFormat) {
        case DISPLAY_COLOR_FORMAT_RGB565:
        case DISPLAY_COLOR_FORMAT_BGR565:
        case DISPLAY_COLOR_FORMAT_RGB565_SWAPPED:
        case DISPLAY_COLOR_FORMAT_BGR565_SWAPPED: {
            const enum DisplayColorFormat format = gFallbackFormat;
            fallbackRenderScaled(data, stride, rect.x0, rect.y0, rect.x1, rect.y1,
                gFallbackSmooth, gFallbackSwapAxes, gFallbackMapX, gFallbackMapY, gFallbackMapXF, gFallbackMapYF,
                [format](uint8_t* row, int, int x, uint16_t color) {
                    reinterpret_cast<uint16_t*>(row)[x] = fallbackEncode565(color, format);
                });
            break;
        }
        case DISPLAY_COLOR_FORMAT_RGB888:
            fallbackRenderScaled(data, stride, rect.x0, rect.y0, rect.x1, rect.y1,
                gFallbackSmooth, gFallbackSwapAxes, gFallbackMapX, gFallbackMapY, gFallbackMapXF, gFallbackMapYF,
                [](uint8_t* row, int, int x, uint16_t color) {
                    uint8_t r, g, b;
                    fallbackDecode565(color, r, g, b);
                    row[x * 3] = r;
                    row[x * 3 + 1] = g;
                    row[x * 3 + 2] = b;
                });
            break;
        case DISPLAY_COLOR_FORMAT_GRAYSCALE8:
            fallbackRenderScaled(data, stride, rect.x0, rect.y0, rect.x1, rect.y1,
                gFallbackSmooth, gFallbackSwapAxes, gFallbackMapX, gFallbackMapY, gFallbackMapXF, gFallbackMapYF,
                [](uint8_t* row, int, int x, uint16_t color) {
                    row[x] = fallbackLuma565(color);
                });
            break;
        case DISPLAY_COLOR_FORMAT_MONOCHROME:
            fallbackRenderScaled(data, stride, rect.x0, rect.y0, rect.x1, rect.y1,
                gFallbackSmooth, gFallbackSwapAxes, gFallbackMapX, gFallbackMapY, gFallbackMapXF, gFallbackMapYF,
                [](uint8_t*, int y, int x, uint16_t color) {
                    pixel_buffer_set_pixel_rgb565(gFallbackOutput, x, y, color, PIXEL_BUFFER_CONVERSION_EXACT_BLACK);
                });
            break;
    }

    if (gTouchPanelOverlay && gInput.touch != nullptr && gTouchOverlayVisible) {
        gfx::Surface panelSurface(gFallbackOutput);
        drawTouchOverlayPanel(panelSurface, gInput.touchMask, gInput.touchExit);
    }

    pixel_buffer_msync(gFallbackOutput, 0, 0, gFallbackPanelW, gFallbackPanelH);
    display_draw_bitmap(gFallbackDisplay, 0, 0, gFallbackPanelW, gFallbackPanelH, data);
    gFallbackFrameCount++;
    gFallbackPresentTotalUs += get_micros_since_boot() - start;
    if (gFallbackFrameCount >= 300) {
        LOG_I(TAG, "fallback present stats: %u frames, total %llu us/frame",
              (unsigned)gFallbackFrameCount,
              (unsigned long long)(gFallbackPresentTotalUs / gFallbackFrameCount));
        gFallbackFrameCount = 0;
        gFallbackPresentTotalUs = 0;
    }
}

} // namespace retrolab_hal
