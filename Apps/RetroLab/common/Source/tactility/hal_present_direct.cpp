// SPDX-License-Identifier: GPL-3.0-only
/* hal_present_direct.cpp: part of the Retro Lab Tactility HAL. */
#include "hal_internal.h"

namespace retrolab_hal {

/** Converts a native RGB565 pixel to the panel's declared RGB565 byte/colour order. */
inline uint16_t directEncodePixel(uint16_t c, enum DisplayColorFormat format) {
    switch (format) {
        case DISPLAY_COLOR_FORMAT_RGB565_SWAPPED:
            return static_cast<uint16_t>((c >> 8) | (c << 8));
        case DISPLAY_COLOR_FORMAT_BGR565:
            return static_cast<uint16_t>((c & 0x07E0) | ((c & 0x001F) << 11) | ((c & 0xF800) >> 11));
        case DISPLAY_COLOR_FORMAT_BGR565_SWAPPED: {
            const uint16_t bgr = static_cast<uint16_t>((c & 0x07E0) | ((c & 0x001F) << 11) | ((c & 0xF800) >> 11));
            return static_cast<uint16_t>((bgr >> 8) | (bgr << 8));
        }
        case DISPLAY_COLOR_FORMAT_RGB565:
        default:
            return c;
    }
}

/** Rasterizes the overlay into a 1-byte descriptor map (0 = transparent, otherwise a
 * blend/material kind) so it can be compressed into spans. Only runs on touch state changes. */
void buildDirectOverlayCache(int width, int height, const TouchLayout& layout, uint32_t mask, bool exitPressed) {
    if (gDirectOverlayDesc == nullptr || gDirectOverlaySpans == nullptr || gDirectOverlayRowStart == nullptr) {
        return;
    }
    uint8_t* map = gDirectOverlayDesc;
    std::memset(map, 0, static_cast<size_t>(width) * height);

    auto setPixel = [&](int x, int y, uint8_t kind) {
        if (x >= 0 && x < width && y >= 0 && y < height) {
            map[static_cast<size_t>(y) * width + x] = kind;
        }
    };
    auto fillRect = [&](int x, int y, int w, int h, uint8_t kind) {
        if (w <= 0 || h <= 0) return;
        int x0 = std::max(0, x);
        int y0 = std::max(0, y);
        int x1 = std::min(width, x + w);
        int y1 = std::min(height, y + h);
        for (int row = y0; row < y1; row++) {
            std::memset(map + static_cast<size_t>(row) * width + x0, kind, static_cast<size_t>(x1 - x0));
        }
    };
    auto outlineRect = [&](int x, int y, int w, int h, uint8_t kind) {
        if (w <= 0 || h <= 0) return;
        fillRect(x, y, w, 1, kind);
        fillRect(x, y + h - 1, w, 1, kind);
        fillRect(x, y + 1, 1, h - 2, kind);
        fillRect(x + w - 1, y + 1, 1, h - 2, kind);
    };
    auto fillCircle = [&](int cx, int cy, int radius, uint8_t kind) {
        for (int dy = -radius; dy <= radius; dy++) {
            const int half = static_cast<int>(std::sqrt(static_cast<float>(radius * radius - dy * dy)));
            fillRect(cx - half, cy + dy, half * 2 + 1, 1, kind);
        }
    };
    auto outlineCircle = [&](int cx, int cy, int radius, uint8_t kind) {
        int x = radius;
        int y = 0;
        int err = 1 - radius;
        while (x >= y) {
            setPixel(cx + x, cy + y, kind);
            setPixel(cx + y, cy + x, kind);
            setPixel(cx - y, cy + x, kind);
            setPixel(cx - x, cy + y, kind);
            setPixel(cx - x, cy - y, kind);
            setPixel(cx - y, cy - x, kind);
            setPixel(cx + y, cy - x, kind);
            setPixel(cx + x, cy - y, kind);
            y++;
            if (err < 0) {
                err += 2 * y + 1;
            } else {
                x--;
                err += 2 * (y - x) + 1;
            }
        }
    };
    auto fillTriangle = [&](int x0, int y0, int x1, int y1, int x2, int y2, uint8_t kind) {
        const int minX = std::min(x0, std::min(x1, x2));
        const int maxX = std::max(x0, std::max(x1, x2));
        const int minY = std::min(y0, std::min(y1, y2));
        const int maxY = std::max(y0, std::max(y1, y2));
        const int area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (area == 0) return;
        for (int y = minY; y <= maxY; y++) {
            const int py = 2 * y + 1;
            for (int x = minX; x <= maxX; x++) {
                const int px = 2 * x + 1;
                const int e0 = (x1 - x0) * (py - 2 * y0) - (y1 - y0) * (px - 2 * x0);
                const int e1 = (x2 - x1) * (py - 2 * y1) - (y2 - y1) * (px - 2 * x1);
                const int e2 = (x0 - x2) * (py - 2 * y2) - (y0 - y2) * (px - 2 * x2);
                if ((area > 0 && e0 >= 0 && e1 >= 0 && e2 >= 0) ||
                    (area < 0 && e0 <= 0 && e1 <= 0 && e2 <= 0)) {
                    setPixel(x, y, kind);
                }
            }
        }
    };
    auto drawText = [&](const char* text, int centerX, int centerY, int scale, uint8_t kind) {
        const gfx::Font& font = gfx::FONT_5X7;
        int x = centerX - textWidth(text, scale) / 2;
        const int y = centerY - font.glyphHeight * scale / 2;
        for (size_t index = 0; text[index] != '\0'; index++) {
            const uint8_t* glyph = font.glyph(text[index]);
            if (glyph != nullptr) {
                for (int col = 0; col < font.glyphWidth; col++) {
                    const uint8_t bits = glyph[col];
                    for (int row = 0; row < font.glyphHeight; row++) {
                        if ((bits & (1u << row)) != 0) {
                            if (scale == 1) {
                                setPixel(x + col, y + row, kind);
                            } else {
                                fillRect(x + col * scale, y + row * scale, scale, scale, kind);
                            }
                        }
                    }
                }
            }
            x += font.advanceFor(text[index]) * scale;
        }
    };
    auto circleButton = [&](int cx, int cy, int radius, const char* label, int textScale, bool pressed) {
        fillCircle(cx, cy, radius, pressed ? OVL_RED120 : OVL_BLACK70);
        outlineCircle(cx, cy, radius, OVL_WHITE_OPAQUE);
        drawText(label, cx, cy, textScale, OVL_WHITE_OPAQUE);
    };
    auto rectButton = [&](int x, int y, int w, int h, const char* label, int textScale, bool pressed,
                          uint8_t normalLabelKind) {
        fillRect(x, y, w, h, pressed ? OVL_RED120 : OVL_BLACK70);
        outlineRect(x, y, w, h, OVL_WHITE_OPAQUE);
        drawText(label, x + w / 2, y + h / 2, textScale, pressed ? OVL_WHITE_OPAQUE : normalLabelKind);
    };

    const int cell = layout.dpadCell;
    const int d = layout.dpadX;
    const int y = layout.dpadY;
    const int cx = d + cell * 3 / 2;
    const int cy = y + cell * 3 / 2;
    fillRect(d, y + cell, cell * 3, cell, OVL_BLACK70);
    fillRect(d + cell, y, cell, cell, OVL_BLACK70);
    fillRect(d + cell, y + cell * 2, cell, cell, OVL_BLACK70);
    if (mask & RG_KEY_UP) fillRect(d + cell, y, cell, cell, OVL_RED120);
    if (mask & RG_KEY_DOWN) fillRect(d + cell, y + cell * 2, cell, cell, OVL_RED120);
    if (mask & RG_KEY_LEFT) fillRect(d, y + cell, cell, cell, OVL_RED120);
    if (mask & RG_KEY_RIGHT) fillRect(d + cell * 2, y + cell, cell, cell, OVL_RED120);
    // White outline of the cross (1 px).
    fillRect(d + cell, y, cell, 1, OVL_WHITE_OPAQUE);
    fillRect(d + cell, y + cell * 3 - 1, cell, 1, OVL_WHITE_OPAQUE);
    fillRect(d + cell, y, 1, cell, OVL_WHITE_OPAQUE);
    fillRect(d + cell, y + cell * 2, 1, cell, OVL_WHITE_OPAQUE);
    fillRect(d + cell * 2 - 1, y, 1, cell, OVL_WHITE_OPAQUE);
    fillRect(d + cell * 2 - 1, y + cell * 2, 1, cell, OVL_WHITE_OPAQUE);
    fillRect(d, y + cell, cell, 1, OVL_WHITE_OPAQUE);
    fillRect(d, y + cell * 2 - 1, cell, 1, OVL_WHITE_OPAQUE);
    fillRect(d + cell * 2, y + cell, cell, 1, OVL_WHITE_OPAQUE);
    fillRect(d + cell * 2, y + cell * 2 - 1, cell, 1, OVL_WHITE_OPAQUE);
    fillRect(d, y + cell, 1, cell, OVL_WHITE_OPAQUE);
    fillRect(d + cell * 3 - 1, y + cell, 1, cell, OVL_WHITE_OPAQUE);
    const int s = cell * 28 / 100;
    fillTriangle(cx, y + cell / 2 - s, cx - s, y + cell / 2 + s, cx + s, y + cell / 2 + s, OVL_WHITE_OPAQUE);
    fillTriangle(cx, y + cell * 5 / 2 + s, cx - s, y + cell * 5 / 2 - s, cx + s, y + cell * 5 / 2 - s, OVL_WHITE_OPAQUE);
    fillTriangle(d + cell / 2 - s, cy, d + cell / 2 + s, cy - s, d + cell / 2 + s, cy + s, OVL_WHITE_OPAQUE);
    fillTriangle(d + cell * 5 / 2 + s, cy, d + cell * 5 / 2 - s, cy - s, d + cell * 5 / 2 - s, cy + s, OVL_WHITE_OPAQUE);

    circleButton(layout.aCx, layout.aCy, layout.aR, "A", layout.buttonTextScale, (mask & RG_KEY_A) != 0);
    circleButton(layout.bCx, layout.bCy, layout.bR, "B", layout.buttonTextScale, (mask & RG_KEY_B) != 0);
    if (layout.lW > 0 && layout.rW > 0) {
        rectButton(layout.lX, layout.lY, layout.lW, layout.lH, "L", layout.textScale,
                   (mask & RG_KEY_L) != 0, OVL_WHITE_OPAQUE);
        rectButton(layout.rX, layout.rY, layout.rW, layout.rH, "R", layout.textScale,
                   (mask & RG_KEY_R) != 0, OVL_WHITE_OPAQUE);
    }
    rectButton(layout.selX, layout.selY, layout.selW, layout.selH, "SEL", layout.textScale,
               (mask & RG_KEY_SELECT) != 0, OVL_WHITE_OPAQUE);
    rectButton(layout.startX, layout.startY, layout.startW, layout.startH, "STA", layout.textScale,
               (mask & RG_KEY_START) != 0, OVL_WHITE_OPAQUE);
    rectButton(layout.exitX, layout.exitY, layout.exitW, layout.exitH, "M", layout.textScale,
               exitPressed, OVL_RED_OPAQUE);

    // Compress each row into runs of equal descriptor kind.
    int spanCount = 0;
    for (int row = 0; row < height; row++) {
        gDirectOverlayRowStart[row] = static_cast<uint16_t>(spanCount);
        const uint8_t* pixels = map + static_cast<size_t>(row) * width;
        int x = 0;
        while (x < width) {
            const uint8_t kind = pixels[x];
            if (kind == OVL_NONE) {
                x++;
                continue;
            }
            const int start = x;
            x++;
            while (x < width && pixels[x] == kind) {
                x++;
            }
            if (spanCount < gDirectOverlaySpanCapacity) {
                gDirectOverlaySpans[spanCount++] = OverlaySpan {
                    static_cast<uint16_t>(start),
                    static_cast<uint16_t>(x - start),
                    kind,
                    0,
                };
            }
        }
    }
    gDirectOverlayRowStart[height] = static_cast<uint16_t>(spanCount);
    gDirectOverlayCachedMask = mask;
    gDirectOverlayCachedExit = exitPressed;
    gDirectOverlayCacheValid = true;
}

/** Blends cached overlay spans for rows [bandY0, bandY0 + bandRows) into an internal DMA band. */
void applyDirectOverlayBand(uint16_t* band, int width, int bandY0, int bandRows) {
    if (band == nullptr || width <= 0 || bandRows <= 0 || !gDirectOverlayCacheValid) {
        return;
    }
    const int height = gPresentHeight;
    const int yEnd = std::min(height, bandY0 + bandRows);
    for (int y = bandY0; y < yEnd; y++) {
        uint16_t* rowPixels = band + static_cast<size_t>(y - bandY0) * width;
        const int startIndex = gDirectOverlayRowStart[y];
        const int endIndex = gDirectOverlayRowStart[y + 1];
        for (int index = startIndex; index < endIndex; index++) {
            const OverlaySpan& span = gDirectOverlaySpans[index];
            uint16_t* p = rowPixels + span.x;
            const int len = span.len;
            switch (span.kind) {
                case OVL_WHITE_OPAQUE:
                    for (int i = 0; i < len; i++) p[i] = OVERLAY_WHITE;
                    break;
                case OVL_RED_OPAQUE:
                    for (int i = 0; i < len; i++) p[i] = OVERLAY_RED;
                    break;
                case OVL_BLACK70:
                    for (int i = 0; i < len; i++) {
                        const uint32_t v = p[i];
                        const uint32_t r = ((v >> 11) & 0x1Fu) * 186u >> 8;
                        const uint32_t g = ((v >> 5) & 0x3Fu) * 186u >> 8;
                        const uint32_t b = (v & 0x1Fu) * 186u >> 8;
                        p[i] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                    }
                    break;
                case OVL_RED120:
                    for (int i = 0; i < len; i++) {
                        const uint32_t v = p[i];
                        const uint32_t r = (31u * 120u + ((v >> 11) & 0x1Fu) * 136u) >> 8;
                        const uint32_t g = (((v >> 5) & 0x3Fu) * 136u) >> 8;
                        const uint32_t b = ((v & 0x1Fu) * 136u) >> 8;
                        p[i] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
                    }
                    break;
                default:
                    break;
            }
        }
    }
}

void composeDirectFrame(uint16_t* dst) {
    const uint64_t scaleStart = get_micros_since_boot();
    if (gDirectOutW == gWidth && gDirectOutH == gHeight) {
        // NES direct path is 1:1 (256x224 on a 320x240 panel): no per-pixel map needed.
        std::memcpy(dst, gFramebuffer, static_cast<size_t>(gDirectOutW) * gDirectOutH * sizeof(uint16_t));
    } else if (gDirectOutW * 2 == gWidth * 3 && gDirectOutH * 2 == gHeight * 3 && (gWidth & 1) == 0) {
        // 1.5x (GB 160x144 -> 240x216): every two source rows/columns become three. Unrolled
        // pattern: pair (a,b) -> a,a,b, so no lookup tables are read per row.
        uint16_t* out = dst;
        const uint16_t* src = gFramebuffer;
        for (int sy = 0; sy < gHeight; sy += 2) {
            for (int pairRow = 0; pairRow < 3; pairRow++) {
                const uint16_t* srow = src + static_cast<size_t>(pairRow == 2 ? sy + 1 : sy) * gWidth;
                uint16_t* drow = out;
                if (pairRow == 1) {
                    std::memcpy(drow, drow - gDirectOutW, static_cast<size_t>(gDirectOutW) * sizeof(uint16_t));
                } else {
                    // Eight source pixels (four pairs) become twelve output pixels: write them as
                    // three aligned 64-bit stores instead of twelve 16-bit stores. gWidth=160 is a
                    // multiple of 8, so this is the whole row for Game Boy.
                    int sx = 0;
                    for (; sx + 8 <= gWidth; sx += 8) {
                        const uint32_t p0 = *reinterpret_cast<const uint32_t*>(srow + sx);
                        const uint32_t p1 = *reinterpret_cast<const uint32_t*>(srow + sx + 2);
                        const uint32_t p2 = *reinterpret_cast<const uint32_t*>(srow + sx + 4);
                        const uint32_t p3 = *reinterpret_cast<const uint32_t*>(srow + sx + 6);
                        const uint64_t s0 = p0 & 0xFFFFu;
                        const uint64_t s1 = p0 >> 16;
                        const uint64_t s2 = p1 & 0xFFFFu;
                        const uint64_t s3 = p1 >> 16;
                        const uint64_t s4 = p2 & 0xFFFFu;
                        const uint64_t s5 = p2 >> 16;
                        const uint64_t s6 = p3 & 0xFFFFu;
                        const uint64_t s7 = p3 >> 16;
                        uint64_t* d64 = reinterpret_cast<uint64_t*>(drow);
                        d64[0] = s0 | (s0 << 16) | (s1 << 32) | (s2 << 48);
                        d64[1] = s2 | (s3 << 16) | (s4 << 32) | (s4 << 48);
                        d64[2] = s5 | (s6 << 16) | (s6 << 32) | (s7 << 48);
                        drow += 12;
                    }
                    for (; sx < gWidth; sx += 2) {
                        const uint16_t a = srow[sx];
                        drow[0] = a;
                        drow[1] = a;
                        drow[2] = srow[sx + 1];
                        drow += 3;
                    }
                }
                out += gDirectOutW;
            }
        }
    } else {
        for (int y = 0; y < gDirectOutH; y++) {
            const int sy = gDirectYMap[y];
            uint16_t* dstRow = dst + static_cast<size_t>(y) * gDirectOutW;
            if (y > 0 && sy == gDirectYMap[y - 1]) {
                // Half-step scales duplicate output rows (1.5x: every other row): copy instead of
                // running the horizontal lookup again.
                std::memcpy(dstRow, dstRow - gDirectOutW, static_cast<size_t>(gDirectOutW) * sizeof(uint16_t));
                continue;
            }
            const uint16_t* srcRow = gFramebuffer + static_cast<size_t>(sy) * gWidth;
            for (int x = 0; x < gDirectOutW; x++) {
                dstRow[x] = srcRow[gDirectXMap[x]];
            }
        }
    }
    const uint64_t scaleEnd = get_micros_since_boot();
    gDirectScaleUs += scaleEnd - scaleStart;
}

void directPresentTask(void*) {
    uint64_t localPushUs = 0;
    uint64_t localOverlayUs = 0;
    uint32_t localOverlayJobs = 0;
    uint32_t localJobs = 0;
    while (!gDirectStop.load(std::memory_order_acquire)) {
        DirectJob job {};
        if (xQueueReceive(gDirectQueue, &job, pdMS_TO_TICKS(50)) != pdTRUE) {
            continue;
        }
        if (job.slot < 0 || job.slot > 1 || gDirectStop.load(std::memory_order_acquire)) {
            break;
        }
        const int slot = job.slot;
        const bool scaled = job.scaled;

        const uint64_t start = get_micros_since_boot();
        const uint16_t* src = scaled ? gDirectSrcFrames[slot] : gDirectFrames[slot];
        const int outW = gDirectOutW;
        const int outH = gDirectOutH;
        const int bandRows = gDirectBandRows;
        const enum DisplayColorFormat format = gDirectFormat;
        uint16_t* band = reinterpret_cast<uint16_t*>(gDirectBand);
        const bool fastCopy = format == DISPLAY_COLOR_FORMAT_RGB565;
        const bool fastScale1p5 = fastCopy && outW * 2 == gWidth * 3 && (gWidth & 7) == 0;
        uint64_t overlayUs = 0;
        if (job.overlayVisible &&
            (!gDirectOverlayCacheValid || gDirectOverlayCachedMask != job.touchMask ||
                gDirectOverlayCachedExit != job.touchExit)) {
            const uint64_t buildStart = get_micros_since_boot();
            buildDirectOverlayCache(outW, outH, gTouchLayout, job.touchMask, job.touchExit);
            overlayUs += get_micros_since_boot() - buildStart;
        }

        for (int row = 0; row < outH; row += bandRows) {
            const int rows = outH - row < bandRows ? outH - row : bandRows;
            if (!scaled) {
                for (int r = 0; r < rows; r++) {
                    const uint16_t* srcRow = src + static_cast<size_t>(row + r) * outW;
                    uint16_t* dstRow = band + static_cast<size_t>(r) * outW;
                    if (fastCopy) {
                        std::memcpy(dstRow, srcRow, static_cast<size_t>(outW) * sizeof(uint16_t));
                    } else {
                        for (int x = 0; x < outW; x++) {
                            dstRow[x] = directEncodePixel(srcRow[x], format);
                        }
                    }
                }
            } else {
                for (int r = 0; r < rows; r++) {
                    const int oy = row + r;
                    const int sy = gDirectYMap[oy];
                    uint16_t* dstRow = band + static_cast<size_t>(r) * outW;
                    if (r > 0 && sy == gDirectYMap[oy - 1]) {
                        std::memcpy(dstRow, dstRow - outW, static_cast<size_t>(outW) * sizeof(uint16_t));
                        continue;
                    }
                    const uint16_t* srcRow = src + static_cast<size_t>(sy) * gWidth;
                    if (fastScale1p5) {
                        uint16_t* drow = dstRow;
                        int sx = 0;
                        for (; sx + 8 <= gWidth; sx += 8) {
                            const uint32_t p0 = *reinterpret_cast<const uint32_t*>(srcRow + sx);
                            const uint32_t p1 = *reinterpret_cast<const uint32_t*>(srcRow + sx + 2);
                            const uint32_t p2 = *reinterpret_cast<const uint32_t*>(srcRow + sx + 4);
                            const uint32_t p3 = *reinterpret_cast<const uint32_t*>(srcRow + sx + 6);
                            const uint64_t s0 = p0 & 0xFFFFu;
                            const uint64_t s1 = p0 >> 16;
                            const uint64_t s2 = p1 & 0xFFFFu;
                            const uint64_t s3 = p1 >> 16;
                            const uint64_t s4 = p2 & 0xFFFFu;
                            const uint64_t s5 = p2 >> 16;
                            const uint64_t s6 = p3 & 0xFFFFu;
                            const uint64_t s7 = p3 >> 16;
                            uint64_t* d64 = reinterpret_cast<uint64_t*>(drow);
                            d64[0] = s0 | (s0 << 16) | (s1 << 32) | (s2 << 48);
                            d64[1] = s2 | (s3 << 16) | (s4 << 32) | (s4 << 48);
                            d64[2] = s5 | (s6 << 16) | (s6 << 32) | (s7 << 48);
                            drow += 12;
                        }
                        for (; sx < gWidth; sx += 2) {
                            const uint16_t a = srcRow[sx];
                            drow[0] = a;
                            drow[1] = a;
                            drow[2] = srcRow[sx + 1];
                            drow += 3;
                        }
                    } else {
                        for (int x = 0; x < outW; x++) {
                            const uint16_t color = srcRow[gDirectXMap[x]];
                            dstRow[x] = fastCopy ? color : directEncodePixel(color, format);
                        }
                    }
                }
            }
            if (job.overlayVisible) {
                const uint64_t overlayStart = get_micros_since_boot();
                applyDirectOverlayBand(band, outW, row, rows);
                overlayUs += get_micros_since_boot() - overlayStart;
            }
            display_draw_bitmap(
                gDirectDisplay,
                gDirectOutX, gDirectOutY + row,
                gDirectOutX + outW, gDirectOutY + row + rows,
                gDirectBand
            );
        }

        const uint64_t pushUs = get_micros_since_boot() - start;
        xSemaphoreGive(scaled ? gDirectSrcFree[slot] : gDirectFree[slot]);

        localPushUs += pushUs;
        localJobs++;
        if (job.overlayVisible) {
            localOverlayUs += overlayUs;
            localOverlayJobs++;
        }
        if (localJobs >= 300) {
            LOG_I(TAG, "direct present stats: %u frames, push %llu us, overlay %llu us on %u frames, dropped %u, audio ring queued %u",
                  (unsigned)localJobs,
                  (unsigned long long)(localPushUs / localJobs),
                  (unsigned long long)(localOverlayJobs > 0 ? localOverlayUs / localOverlayJobs : 0),
                  (unsigned)localOverlayJobs,
                  (unsigned)gDirectDropped.load(std::memory_order_relaxed),
                  (unsigned)(gAudio.writeIndex.load(std::memory_order_relaxed) - gAudio.readIndex.load(std::memory_order_relaxed)));
            localPushUs = 0;
            localOverlayUs = 0;
            localOverlayJobs = 0;
            localJobs = 0;
        }
    }
    if (gDirectStopped != nullptr) {
        xSemaphoreGive(gDirectStopped);
    }
    vTaskSuspend(nullptr);
}

void releaseDirectResources() {
    if (gDirectQueue != nullptr) {
        vQueueDelete(gDirectQueue);
        gDirectQueue = nullptr;
    }
    for (int i = 0; i < 2; i++) {
        if (gDirectFree[i] != nullptr) {
            vSemaphoreDelete(gDirectFree[i]);
            gDirectFree[i] = nullptr;
        }
        if (gDirectSrcFree[i] != nullptr) {
            vSemaphoreDelete(gDirectSrcFree[i]);
            gDirectSrcFree[i] = nullptr;
        }
        if (gDirectViews[i] != nullptr) {
            pixel_buffer_free(gDirectViews[i]);
            gDirectViews[i] = nullptr;
        }
        if (gDirectSrcViews[i] != nullptr) {
            pixel_buffer_free(gDirectSrcViews[i]);
            gDirectSrcViews[i] = nullptr;
        }
        if (gDirectFrames[i] != nullptr) {
            memory_free(gDirectFrames[i]);
            gDirectFrames[i] = nullptr;
        }
        if (gDirectSrcFrames[i] != nullptr) {
            memory_free(gDirectSrcFrames[i]);
            gDirectSrcFrames[i] = nullptr;
        }
    }
    if (gDirectOverlayDesc != nullptr) {
        memory_free(gDirectOverlayDesc);
        gDirectOverlayDesc = nullptr;
    }
    if (gDirectOverlaySpans != nullptr) {
        memory_free(gDirectOverlaySpans);
        gDirectOverlaySpans = nullptr;
    }
    if (gDirectOverlayRowStart != nullptr) {
        memory_free(gDirectOverlayRowStart);
        gDirectOverlayRowStart = nullptr;
    }
    gDirectOverlaySpanCapacity = 0;
    gDirectOverlayCacheValid = false;
    gDirectScaledFrames = false;
    gDirectSrcNextSlot = 0;
    gDirectSrcAcquiredSlot = -1;
    if (gDirectStopped != nullptr) {
        vSemaphoreDelete(gDirectStopped);
        gDirectStopped = nullptr;
    }
    if (gDirectBand != nullptr) {
        memory_free(gDirectBand);
        gDirectBand = nullptr;
    }
    delete[] gDirectXMap;
    gDirectXMap = nullptr;
    delete[] gDirectYMap;
    gDirectYMap = nullptr;
    gDirectDisplay = nullptr;
    gDirectPanelWidth = 0;
    gDirectPanelHeight = 0;
    gDirectOutX = gDirectOutY = gDirectOutW = gDirectOutH = 0;
    gDirectOneToOne = false;
    gDirectAcquiredSlot = -1;
    gDirectBandRows = 0;
    gDirectTask = nullptr;
}

/**
 * Sets up the direct SPI path for a native-landscape, touchless RGB565 panel. The caller keeps
 * its display reference on success; on failure nothing is retained and the caller can fall back
 * to gfx::Target.
 */
bool setupDirectPresent(Device* display, int panelW, int panelH, enum DisplayColorFormat format) {
    const int stepsW = (panelW * 2) / gWidth;
    const int stepsH = (panelH * 2) / gHeight;
    int steps = stepsW < stepsH ? stepsW : stepsH;
    int outW = 0;
    int outH = 0;
    const int integerScale = std::min(panelW / gWidth, panelH / gHeight);
    if (gVideoScaleMode == 1 && integerScale >= 1) {
        steps = integerScale * 2;
        outW = gWidth * integerScale;
        outH = gHeight * integerScale;
    } else if (steps < 2) {
        // Small panel: fit fractionally (0.5x/1x steps would leave most of the panel black).
        if (static_cast<int64_t>(panelW) * gHeight >= static_cast<int64_t>(panelH) * gWidth) {
            outH = panelH;
            outW = (static_cast<int64_t>(gWidth) * panelH) / gHeight;
        } else {
            outW = panelW;
            outH = (static_cast<int64_t>(gHeight) * panelW) / gWidth;
        }
        if (outW < 1) outW = 1;
        if (outH < 1) outH = 1;
        steps = 0;
    } else {
        while (steps > 2 && ((gWidth * steps) / 2 > panelW || (gHeight * steps) / 2 > panelH)) {
            steps--;
        }
        outW = (gWidth * steps) / 2;
        outH = (gHeight * steps) / 2;
    }
    if (outW < 1 || outH < 1 || outW > panelW || outH > panelH) {
        LOG_W(TAG, "Direct path rejected: game %ux%u does not fit %dx%d", gWidth, gHeight, panelW, panelH);
        return false;
    }
    gPresentWidth = outW;
    gPresentHeight = outH;
    gDirectOutW = outW;
    gDirectOutH = outH;
    gDirectOneToOne = outW == gWidth && outH == gHeight;
    gDirectAcquiredSlot = -1;
    gDirectSrcAcquiredSlot = -1;
    gDirectSrcNextSlot = 0;
    gDirectScaledFrames = false;
    gDirectOutX = (panelW - outW) / 2;
    gDirectOutY = (panelH - outH) / 2;
    gDirectPanelWidth = panelW;
    gDirectPanelHeight = panelH;
    gDirectFormat = format;

    gDirectXMap = new (std::nothrow) uint16_t[outW];
    gDirectYMap = new (std::nothrow) uint16_t[outH];
    const MemoryPolicy framePolicy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 64 };
    const int overlaySpanCapacity = 1536;
    gDirectOverlayDesc = static_cast<uint8_t*>(memory_alloc_with_policy(static_cast<size_t>(outW) * outH, &framePolicy));
    gDirectOverlaySpans = static_cast<OverlaySpan*>(
        memory_alloc_with_policy(static_cast<size_t>(overlaySpanCapacity) * sizeof(OverlaySpan), &framePolicy));
    gDirectOverlayRowStart = static_cast<uint16_t*>(
        memory_alloc_with_policy(static_cast<size_t>(outH + 1) * sizeof(uint16_t), &framePolicy));
    gDirectOverlaySpanCapacity = overlaySpanCapacity;
    gDirectOverlayCacheValid = false;
    gDirectOverlayCachedMask = 0;
    gDirectOverlayCachedExit = false;
    gDirectFrames[0] = static_cast<uint16_t*>(memory_alloc_with_policy(static_cast<size_t>(outW) * outH * sizeof(uint16_t) + 1024u, &framePolicy));
    gDirectFrames[1] = static_cast<uint16_t*>(memory_alloc_with_policy(static_cast<size_t>(outW) * outH * sizeof(uint16_t) + 1024u, &framePolicy));
    if (gDirectFrames[0] != nullptr) {
        gDirectViews[0] = pixel_buffer_wrap(gDirectFrames[0], DISPLAY_COLOR_FORMAT_RGB565, outW, outH, 0);
    }
    if (gDirectFrames[1] != nullptr) {
        gDirectViews[1] = pixel_buffer_wrap(gDirectFrames[1], DISPLAY_COLOR_FORMAT_RGB565, outW, outH, 0);
    }
    if (!gDirectOneToOne) {
        const size_t srcBytes = static_cast<size_t>(gWidth) * gHeight * sizeof(uint16_t);
        gDirectSrcFrames[0] = static_cast<uint16_t*>(memory_alloc_with_policy(srcBytes + 1024u, &framePolicy));
        gDirectSrcFrames[1] = static_cast<uint16_t*>(memory_alloc_with_policy(srcBytes + 1024u, &framePolicy));
        if (gDirectSrcFrames[0] != nullptr && gDirectSrcFrames[1] != nullptr) {
            gDirectSrcViews[0] = pixel_buffer_wrap(gDirectSrcFrames[0], DISPLAY_COLOR_FORMAT_RGB565, gWidth, gHeight, 0);
            gDirectSrcViews[1] = pixel_buffer_wrap(gDirectSrcFrames[1], DISPLAY_COLOR_FORMAT_RGB565, gWidth, gHeight, 0);
            gDirectScaledFrames = gDirectSrcViews[0] != nullptr && gDirectSrcViews[1] != nullptr;
        }
        if (!gDirectScaledFrames) {
            for (int i = 0; i < 2; i++) {
                if (gDirectSrcViews[i] != nullptr) {
                    pixel_buffer_free(gDirectSrcViews[i]);
                    gDirectSrcViews[i] = nullptr;
                }
                if (gDirectSrcFrames[i] != nullptr) {
                    memory_free(gDirectSrcFrames[i]);
                    gDirectSrcFrames[i] = nullptr;
                }
            }
        }
    }
    const MemoryPolicy bandPolicy = { .required = MEMORY_CAPABILITY_INTERNAL | MEMORY_CAPABILITY_DMA, .desired = 0, .alignment = 64 };
    const int bandBudgets[] = { 32768, 24576, 16384, 8192 };
    for (int bandBudget : bandBudgets) {
        gDirectBandRows = bandBudget / (outW * static_cast<int>(sizeof(uint16_t)));
        if (gDirectBandRows < 1) gDirectBandRows = 1;
        if (gDirectBandRows > outH) gDirectBandRows = outH;
        gDirectBand = static_cast<uint8_t*>(memory_alloc_with_policy(static_cast<size_t>(outW) * gDirectBandRows * sizeof(uint16_t), &bandPolicy));
        if (gDirectBand != nullptr) {
            break;
        }
    }
    gDirectStopped = xSemaphoreCreateBinary();
    gDirectQueue = xQueueCreate(2, sizeof(DirectJob));

    if (gDirectXMap == nullptr || gDirectYMap == nullptr || gDirectFrames[0] == nullptr || gDirectFrames[1] == nullptr ||
        gDirectViews[0] == nullptr || gDirectViews[1] == nullptr ||
        gDirectOverlayDesc == nullptr || gDirectOverlaySpans == nullptr || gDirectOverlayRowStart == nullptr ||
        gDirectBand == nullptr || gDirectStopped == nullptr || gDirectQueue == nullptr) {
        LOG_W(TAG, "Direct path setup failed: maps=%d/%d frames=%d/%d views=%d/%d overlay=%d/%d/%d band=%d sem=%d queue=%d",
              gDirectXMap != nullptr, gDirectYMap != nullptr, gDirectFrames[0] != nullptr, gDirectFrames[1] != nullptr,
              gDirectViews[0] != nullptr, gDirectViews[1] != nullptr,
              gDirectOverlayDesc != nullptr, gDirectOverlaySpans != nullptr, gDirectOverlayRowStart != nullptr,
              gDirectBand != nullptr, gDirectStopped != nullptr, gDirectQueue != nullptr);
        releaseDirectResources();
        return false;
    }
    for (int i = 0; i < 2; i++) {
        gDirectFree[i] = xSemaphoreCreateBinary();
        gDirectSrcFree[i] = xSemaphoreCreateBinary();
        if (gDirectFree[i] == nullptr || gDirectSrcFree[i] == nullptr) {
            releaseDirectResources();
            return false;
        }
        xSemaphoreGive(gDirectFree[i]);
        xSemaphoreGive(gDirectSrcFree[i]);
    }
    for (int i = 0; i < outW; i++) {
        int sx = static_cast<int>((static_cast<int64_t>(i) * gWidth) / outW);
        if (sx >= gWidth) sx = gWidth - 1;
        gDirectXMap[i] = static_cast<uint16_t>(sx);
    }
    for (int i = 0; i < outH; i++) {
        int sy = static_cast<int>((static_cast<int64_t>(i) * gHeight) / outH);
        if (sy >= gHeight) sy = gHeight - 1;
        gDirectYMap[i] = static_cast<uint16_t>(sy);
    }

    // Clear the whole panel once; subsequent frames only push the game rectangle.
    const int clearRows = panelW * 2 <= 8192 ? 8192 / (panelW * 2) : 1;
    const size_t clearBytes = static_cast<size_t>(panelW) * clearRows * sizeof(uint16_t);
    uint8_t* clearBand = static_cast<uint8_t*>(memory_alloc_with_policy(clearBytes, &bandPolicy));
    if (clearBand == nullptr) {
        LOG_W(TAG, "Direct path setup failed: no internal clear band (%u bytes)", (unsigned)clearBytes);
        releaseDirectResources();
        return false;
    }
    std::memset(clearBand, 0, clearBytes);
    bool clearOk = true;
    for (int y = 0; y < panelH && clearOk; y += clearRows) {
        const int rows = panelH - y < clearRows ? panelH - y : clearRows;
        clearOk = display_draw_bitmap(display, 0, y, panelW, y + rows, clearBand) == ERROR_NONE;
    }
    memory_free(clearBand);
    if (!clearOk) {
        LOG_W(TAG, "Direct path setup failed: display clear push failed");
        releaseDirectResources();
        return false;
    }

    // Touch mapping and the overlay work in output-rectangle coordinates; the display worker
    // blends the overlay into its internal DMA band while scaling the frame.
    gPresentWidth = outW;
    gPresentHeight = outH;
    gFrameRect = { gDirectOutX, gDirectOutY, gDirectOutX + outW, gDirectOutY + outH };
    gRotationTurns = 0;
    gTouchPanelOverlay = false;
    applyTouchLayout(outW, outH, nullptr);

    gDirectDisplay = display;
    gDirectStop.store(false, std::memory_order_relaxed);
    gDirectNextSlot = 0;
    gDirectComposeCount = 0;
    gDirectComposeUs = 0;
    gDirectScaleUs = 0;
    gDirectDropped.store(0);

    TaskHandle_t task = nullptr;
#ifdef ESP_PLATFORM
    const int appCore = portNUM_PROCESSORS > 1 ? 1 : 0; // rg_hal_run_session pins the emulator here
    const int workerCore = portNUM_PROCESSORS > 1 ? 0 : 0;
    if (xTaskCreatePinnedToCoreWithCaps(directPresentTask, "retrolab_present", 4096, nullptr, 5, &task, workerCore, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS &&
        xTaskCreatePinnedToCoreWithCaps(directPresentTask, "retrolab_present", 4096, nullptr, 5, &task, workerCore, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        task = nullptr;
    }
#else
    const int appCore = 0;
    const int workerCore = 0;
    if (xTaskCreate(directPresentTask, "retrolab_present", 4096, nullptr, 5, &task) != pdPASS) {
        task = nullptr;
    }
#endif
    if (task == nullptr) {
        LOG_W(TAG, "Direct path setup failed: present worker task creation failed");
        releaseDirectResources();
        return false;
    }
    gDirectTask = task;
    const double scale = steps >= 2 ? steps / 2.0 : static_cast<double>(outW) / gWidth;
    LOG_I(TAG, "Direct panel present: %dx%d at %d,%d (scale %.2f), band %d rows, app core %d, worker core %d, format %d",
          outW, outH, gDirectOutX, gDirectOutY, scale, gDirectBandRows, appCore, workerCore, static_cast<int>(format));
    return true;
}

void shutdownDirectPresent() {
    if (gDirectTask != nullptr) {
        gDirectStop.store(true, std::memory_order_release);
        if (gDirectStopped != nullptr) {
            xSemaphoreTake(gDirectStopped, portMAX_DELAY);
        }
#ifdef ESP_PLATFORM
        vTaskDeleteWithCaps(gDirectTask);
#else
        vTaskDelete(gDirectTask);
#endif
        gDirectTask = nullptr;
        // The worker has exited; freeing resources here is safe. Do not touch gDirectDisplay
        // until after release, which clears it.
    }
    if (gDirectDisplay != nullptr) {
        Device* display = gDirectDisplay;
        releaseDirectResources();
        device_put(display);
    } else {
        releaseDirectResources();
    }
}

} // namespace retrolab_hal
