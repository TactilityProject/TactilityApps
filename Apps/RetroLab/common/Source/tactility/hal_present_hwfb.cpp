// SPDX-License-Identifier: GPL-3.0-only
/* hal_present_hwfb.cpp: part of the Retro Lab Tactility HAL. */
#include "hal_internal.h"

namespace retrolab_hal {

// --- Hardware-framebuffer async present ---------------------------------------------------------

void releaseHwFbResources() {
#if RG_HAS_PPA
    if (gHwFbPpaClient != nullptr) {
        ppa_unregister_client(static_cast<ppa_client_handle_t>(gHwFbPpaClient));
        gHwFbPpaClient = nullptr;
    }
#endif
    if (gHwFbQueue != nullptr) {
        vQueueDelete(gHwFbQueue);
        gHwFbQueue = nullptr;
    }
    if (gHwFbStopped != nullptr) {
        vSemaphoreDelete(gHwFbStopped);
        gHwFbStopped = nullptr;
    }
    for (int i = 0; i < 2; i++) {
        if (gHwFbSrcFree[i] != nullptr) {
            vSemaphoreDelete(gHwFbSrcFree[i]);
            gHwFbSrcFree[i] = nullptr;
        }
        if (gHwFbViews[i] != nullptr) {
            pixel_buffer_free(gHwFbViews[i]);
            gHwFbViews[i] = nullptr;
        }
        if (gHwFbSrcViews[i] != nullptr) {
            pixel_buffer_free(gHwFbSrcViews[i]);
            gHwFbSrcViews[i] = nullptr;
        }
        if (gHwFbSrcFrames[i] != nullptr) {
            memory_free(gHwFbSrcFrames[i]);
            gHwFbSrcFrames[i] = nullptr;
        }
        gHwFbBuffers[i] = nullptr;
    }
    if (gHwFbRow != nullptr) {
        memory_free(gHwFbRow);
        gHwFbRow = nullptr;
    }
    gHwFbScale = 0;
    gHwFbDstX = gHwFbDstY = gHwFbDstW = gHwFbDstH = 0;
    gHwFbNextSlot = 0;
    gHwFbNextFb = 0;
    gHwFbAcquiredSlot = -1;
    gHwFbOverlayOn[0] = false;
    gHwFbOverlayOn[1] = false;
    gHwFbOverlayMask[0] = 0;
    gHwFbOverlayMask[1] = 0;
    gHwFbOverlayExit[0] = false;
    gHwFbOverlayExit[1] = false;
    gHwFbViewGameRect = {};
    gHwFbJobCount = 0;
    gHwFbComposeUs = 0;
    gHwFbPresentUs = 0;
    gHwFbDropped.store(0, std::memory_order_relaxed);
}

void shutdownHwFbPresent() {
    if (gHwFbTask != nullptr) {
        gHwFbStop.store(true, std::memory_order_release);
        if (gHwFbStopped != nullptr) {
            xSemaphoreTake(gHwFbStopped, portMAX_DELAY);
        }
#ifdef ESP_PLATFORM
        vTaskDeleteWithCaps(gHwFbTask);
#else
        vTaskDelete(gHwFbTask);
#endif
        gHwFbTask = nullptr;
    }
    if (gHwFbDisplay != nullptr) {
        Device* display = gHwFbDisplay;
        releaseHwFbResources();
        gHwFbDisplay = nullptr;
        device_put(display);
    } else {
        releaseHwFbResources();
    }
}

/** Writes back only the margin rects that contain touch controls, not the whole panel frame. */
void syncHwFbOverlayRects(int fbIndex) {
    PixelBuffer* view = gHwFbViews[fbIndex];
    if (view == nullptr) {
        return;
    }
    auto syncViewRect = [&](int x, int y, int w, int h) {
        if (w <= 0 || h <= 0) {
            return;
        }
        const gfx::Rect viewRect { x, y, x + w, y + h };
        const gfx::Rect panelRect = viewRectToPanel(viewRect, gPanelWidth, gPanelHeight, gRotationTurns);
        const int x0 = std::max(0, panelRect.x0);
        const int y0 = std::max(0, panelRect.y0);
        const int x1 = std::min(gPanelWidth, panelRect.x1);
        const int y1 = std::min(gPanelHeight, panelRect.y1);
        if (x1 > x0 && y1 > y0) {
            pixel_buffer_msync(view, x0, y0, x1 - x0, y1 - y0);
        }
    };
    const TouchLayout& l = gTouchLayout;
    const int cell = l.dpadCell;
    const int pad = 2;
    syncViewRect(l.dpadX - pad, l.dpadY - pad, cell * 3 + pad * 2, cell * 3 + pad * 2);
    syncViewRect(l.aCx - l.aR - pad, l.aCy - l.aR - pad, (l.aR + pad) * 2 + 1, (l.aR + pad) * 2 + 1);
    syncViewRect(l.bCx - l.bR - pad, l.bCy - l.bR - pad, (l.bR + pad) * 2 + 1, (l.bR + pad) * 2 + 1);
    if (l.lW > 0) {
        syncViewRect(l.lX - pad, l.lY - pad, l.lW + pad * 2, l.lH + pad * 2);
    }
    if (l.rW > 0) {
        syncViewRect(l.rX - pad, l.rY - pad, l.rW + pad * 2, l.rH + pad * 2);
    }
    if (!touchControlOverlapsGame(l.selX, l.selY, l.selW, l.selH)) {
        syncViewRect(l.selX - pad, l.selY - pad, l.selW + pad * 2, l.selH + pad * 2);
    }
    if (!touchControlOverlapsGame(l.startX, l.startY, l.startW, l.startH)) {
        syncViewRect(l.startX - pad, l.startY - pad, l.startW + pad * 2, l.startH + pad * 2);
    }
    syncViewRect(l.exitX - pad, l.exitY - pad, l.exitW + pad * 2, l.exitH + pad * 2);
}

void composeHwFbFrame(const HwFbJob& job) {
    uint16_t* source = gHwFbSrcFrames[job.srcSlot];
    if (!gTouchPanelOverlay && job.overlayVisible && gHwFbSrcViews[job.srcSlot] != nullptr) {
        gfx::Surface sourceSurface(gHwFbSrcViews[job.srcSlot]);
        drawTouchOverlayAlpha(sourceSurface, gTouchLayout, job.touchMask, job.touchExit);
    } else if (gTouchPanelOverlay && job.overlayVisible && gHwFbSrcViews[job.srcSlot] != nullptr) {
        // SEL/STA overlap the game rectangle on wide panels. Composite them into the core source
        // frame so PPA includes them in every composited frame; the panel-margin pass handles the
        // remaining controls without touching gameplay pixels.
        drawHwFbOverlayInSource(gHwFbSrcViews[job.srcSlot], job.touchMask, job.touchExit);
    }

    bool syncFullPanel = false;
    bool syncOverlay = false;
#if RG_HAS_PPA
    if (gHwFbPpaClient != nullptr) {
        const int32_t in_w = gWidth;
        const int32_t in_h = gHeight;
        const int32_t out_w = gHwFbPanelW;
        const int32_t out_h = gHwFbPanelH;
        const int32_t dst_x = gHwFbDstX;
        const int32_t dst_y = gHwFbDstY;
        const int32_t dst_w = gHwFbDstW;
        const int32_t dst_h = gHwFbDstH;
        float scale_x;
        float scale_y;
        ppa_srm_rotation_angle_t angle = PPA_SRM_ROTATION_ANGLE_0;
        switch (gRotationTurns & 3) {
            case 1:
                scale_x = static_cast<float>(dst_h) / static_cast<float>(in_w);
                scale_y = static_cast<float>(dst_w) / static_cast<float>(in_h);
                angle = PPA_SRM_ROTATION_ANGLE_90;
                break;
            case 2:
                scale_x = static_cast<float>(dst_w) / static_cast<float>(in_w);
                scale_y = static_cast<float>(dst_h) / static_cast<float>(in_h);
                angle = PPA_SRM_ROTATION_ANGLE_180;
                break;
            case 3:
                scale_x = static_cast<float>(dst_h) / static_cast<float>(in_w);
                scale_y = static_cast<float>(dst_w) / static_cast<float>(in_h);
                angle = PPA_SRM_ROTATION_ANGLE_270;
                break;
            default:
                scale_x = static_cast<float>(dst_w) / static_cast<float>(in_w);
                scale_y = static_cast<float>(dst_h) / static_cast<float>(in_h);
                break;
        }
        ppa_srm_oper_config_t config = {
            .in = {
                .buffer = source,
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
                .buffer = gHwFbBuffers[job.fbIndex],
                .buffer_size = static_cast<uint32_t>(out_w * out_h * 2),
                .pic_w = static_cast<uint32_t>(out_w),
                .pic_h = static_cast<uint32_t>(out_h),
                .block_offset_x = static_cast<uint32_t>(dst_x),
                .block_offset_y = static_cast<uint32_t>(dst_y),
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
        if (ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(gHwFbPpaClient), &config) != ESP_OK) {
            LOG_E(TAG, "hwfb PPA transfer failed");
        }
    } else
#endif
    {
        auto* destination = static_cast<uint16_t*>(gHwFbBuffers[job.fbIndex]);
        const int sourceStride = gWidth;
        const int outputStride = gHwFbPanelW;
        const int scale = gHwFbScale;
        const int dstX = gHwFbDstX;
        const int dstY = gHwFbDstY;
        const int dstW = gHwFbDstW;
        const int sourceWidth = gWidth;
        const int sourceHeight = gHeight;
        uint16_t* row = gHwFbRow;
        const size_t rowBytes = static_cast<size_t>(dstW) * sizeof(uint16_t);
        auto copyRow = [&](int localY) {
            std::memcpy(destination + static_cast<size_t>(dstY + localY) * outputStride + dstX, row, rowBytes);
        };

        switch (gRotationTurns & 3) {
            case 1:
                for (int group = 0; group < sourceWidth; group++) {
                    const int sx = sourceWidth - 1 - group;
                    for (int sy = 0; sy < sourceHeight; sy++) {
                        const uint16_t pixel = source[static_cast<size_t>(sy) * sourceStride + sx];
                        uint16_t* out = row + static_cast<size_t>(sy) * scale;
                        for (int k = 0; k < scale; k++) {
                            out[k] = pixel;
                        }
                    }
                    for (int r = 0; r < scale; r++) {
                        copyRow(group * scale + r);
                    }
                }
                break;
            case 2:
                for (int group = 0; group < sourceHeight; group++) {
                    const int sy = sourceHeight - 1 - group;
                    const uint16_t* src = source + static_cast<size_t>(sy) * sourceStride;
                    for (int kx = 0; kx < sourceWidth; kx++) {
                        const uint16_t pixel = src[sourceWidth - 1 - kx];
                        uint16_t* out = row + static_cast<size_t>(kx) * scale;
                        for (int k = 0; k < scale; k++) {
                            out[k] = pixel;
                        }
                    }
                    for (int r = 0; r < scale; r++) {
                        copyRow(group * scale + r);
                    }
                }
                break;
            case 3:
                for (int group = 0; group < sourceWidth; group++) {
                    const int sx = group;
                    for (int ky = 0; ky < sourceHeight; ky++) {
                        const int sy = sourceHeight - 1 - ky;
                        const uint16_t pixel = source[static_cast<size_t>(sy) * sourceStride + sx];
                        uint16_t* out = row + static_cast<size_t>(ky) * scale;
                        for (int k = 0; k < scale; k++) {
                            out[k] = pixel;
                        }
                    }
                    for (int r = 0; r < scale; r++) {
                        copyRow(group * scale + r);
                    }
                }
                break;
            default:
                for (int sy = 0; sy < sourceHeight; sy++) {
                    const uint16_t* src = source + static_cast<size_t>(sy) * sourceStride;
                    for (int sx = 0; sx < sourceWidth; sx++) {
                        const uint16_t pixel = src[sx];
                        uint16_t* out = row + static_cast<size_t>(sx) * scale;
                        for (int k = 0; k < scale; k++) {
                            out[k] = pixel;
                        }
                    }
                    for (int r = 0; r < scale; r++) {
                        copyRow(sy * scale + r);
                    }
                }
                break;
        }
        syncFullPanel = true;
    }

    if (gTouchPanelOverlay && gHwFbViews[job.fbIndex] != nullptr) {
        // Margin controls do not overlap gameplay pixels, so they are drawn and cache-synced only
        // when the touch state changes (erasing only margin controls, never game-rect pixels).
        const int fb = job.fbIndex;
        if (gHwFbOverlayEraseAll[fb]) {
            gfx::Surface panelSurface(gHwFbViews[fb]);
            const gfx::Rect& g = gFrameRect;
            panelSurface.fillRect(0, 0, gPanelWidth, std::max(0, g.y0), 0x0000);
            panelSurface.fillRect(0, std::min(gPanelHeight, g.y1), gPanelWidth,
                                  std::max(0, gPanelHeight - g.y1), 0x0000);
            panelSurface.fillRect(0, std::max(0, g.y0), std::max(0, g.x0), std::max(0, g.height()), 0x0000);
            panelSurface.fillRect(std::min(gPanelWidth, g.x1), std::max(0, g.y0),
                                  std::max(0, gPanelWidth - g.x1), std::max(0, g.height()), 0x0000);
            gHwFbOverlayEraseAll[fb] = false;
            gHwFbOverlayOn[fb] = false;
            syncFullPanel = true;
        }
        if (job.overlayVisible) {
            const bool changed = !gHwFbOverlayOn[fb] || gHwFbOverlayMask[fb] != job.touchMask ||
                gHwFbOverlayExit[fb] != job.touchExit;
            if (changed) {
                gfx::Surface panelSurface(gHwFbViews[fb]);
                drawTouchOverlayPanelMargins(panelSurface, job.touchMask, job.touchExit);
                gHwFbOverlayOn[fb] = true;
                gHwFbOverlayMask[fb] = job.touchMask;
                gHwFbOverlayExit[fb] = job.touchExit;
                syncOverlay = true;
            }
        } else if (gHwFbOverlayOn[fb]) {
            gfx::Surface panelSurface(gHwFbViews[fb]);
            eraseTouchOverlayPanelMargins(panelSurface);
            gHwFbOverlayOn[fb] = false;
            syncOverlay = true;
        }
    }
    if (syncFullPanel) {
        pixel_buffer_msync(gHwFbViews[job.fbIndex], 0, 0, gHwFbPanelW, gHwFbPanelH);
    } else if (syncOverlay) {
        syncHwFbOverlayRects(job.fbIndex);
    }
}

void hwFbPresentTask(void*) {
    HwFbJob job {};
    while (!gHwFbStop.load(std::memory_order_acquire)) {
        if (xQueueReceive(gHwFbQueue, &job, pdMS_TO_TICKS(50)) != pdTRUE) {
            continue;
        }
        if (gHwFbStop.load(std::memory_order_acquire)) {
            break;
        }
        const uint64_t composeStart = get_micros_since_boot();
        composeHwFbFrame(job);
        const uint64_t composeEnd = get_micros_since_boot();
        // The source frame is no longer needed; let the emulator fill it for the next frame
        // while the panel buffer is handed to the display.
        xSemaphoreGive(gHwFbSrcFree[job.srcSlot]);
        display_draw_bitmap(gHwFbDisplay, 0, 0, gHwFbPanelW, gHwFbPanelH, gHwFbBuffers[job.fbIndex]);
        const uint64_t presentEnd = get_micros_since_boot();
        gHwFbJobCount++;
        gHwFbComposeUs += composeEnd - composeStart;
        gHwFbPresentUs += presentEnd - composeEnd;
        if (gHwFbJobCount >= 300) {
            LOG_I(TAG, "hwfb present stats: %u frames, compose %llu us, display %llu us, dropped %u",
                  (unsigned)gHwFbJobCount,
                  (unsigned long long)(gHwFbComposeUs / gHwFbJobCount),
                  (unsigned long long)(gHwFbPresentUs / gHwFbJobCount),
                  (unsigned)gHwFbDropped.load(std::memory_order_relaxed));
            gHwFbJobCount = 0;
            gHwFbComposeUs = 0;
            gHwFbPresentUs = 0;
        }
    }
    if (gHwFbStopped != nullptr) {
        xSemaphoreGive(gHwFbStopped);
    }
    vTaskSuspend(nullptr);
}

void presentHwFbFrame() {
    if (!gInitialized || gFramebuffer == nullptr) {
        return;
    }
    int slot = -1;
    if (gHwFbAcquiredSlot >= 0) {
        slot = gHwFbAcquiredSlot;
        gHwFbAcquiredSlot = -1;
        pixel_buffer_msync(gHwFbSrcViews[slot], 0, 0, gWidth, gHeight);
    } else {
        int candidate = gHwFbNextSlot;
        if (xSemaphoreTake(gHwFbSrcFree[candidate], 0) == pdTRUE) {
            slot = candidate;
        } else {
            candidate ^= 1;
            if (xSemaphoreTake(gHwFbSrcFree[candidate], 0) == pdTRUE) {
                slot = candidate;
            }
        }
        if (slot < 0) {
            gHwFbDropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        std::memcpy(gHwFbSrcFrames[slot], gFramebuffer, static_cast<size_t>(gWidth) * gHeight * sizeof(uint16_t));
        pixel_buffer_msync(gHwFbSrcViews[slot], 0, 0, gWidth, gHeight);
    }

    HwFbJob job {};
    job.srcSlot = slot;
    job.fbIndex = gHwFbNextFb;
    job.overlayVisible = gInput.touch != nullptr && gTouchOverlayVisible;
    job.overlayErase = gInput.touch != nullptr && !gTouchOverlayVisible && gOverlayErasePending;
    job.touchMask = gInput.touchMask;
    job.touchExit = gInput.touchExit;
    if (xQueueSend(gHwFbQueue, &job, 0) != pdTRUE) {
        gHwFbDropped.fetch_add(1, std::memory_order_relaxed);
        xSemaphoreGive(gHwFbSrcFree[slot]);
        return;
    }
    gHwFbNextSlot = slot ^ 1;
    gHwFbNextFb ^= 1;
    if (job.overlayErase && gTouchPanelOverlay) {
        gOverlayErasePending = false;
    }
}

bool setupHwFbPresent(Device* display, int panelW, int panelH) {
    if (display == nullptr || panelW <= 0 || panelH <= 0) {
        return false;
    }
    const bool portrait = panelW < panelH;
    const int rotation = rg_hal_get_view_rotation(panelW, panelH);
    const int viewW = portrait ? panelH : panelW;
    const int viewH = portrait ? panelW : panelH;
    int fitW = 0;
    int fitH = 0;
    if (static_cast<int64_t>(gWidth) * viewH >= static_cast<int64_t>(viewW) * gHeight) {
        fitW = viewW;
        fitH = static_cast<int>(static_cast<int64_t>(viewW) * gHeight / gWidth);
    } else {
        fitH = viewH;
        fitW = static_cast<int>(static_cast<int64_t>(viewH) * gWidth / gHeight);
    }
    const int scale = std::min(viewW / gWidth, viewH / gHeight);
    if (scale < 1) {
        return false;
    }
    int gameW = gWidth * scale;
    int gameH = gHeight * scale;
    if (static_cast<int64_t>(gameW) * 5 < static_cast<int64_t>(fitW) * 4 ||
        static_cast<int64_t>(gameH) * 5 < static_cast<int64_t>(fitH) * 4) {
#if RG_HAS_PPA
        // The PPA scales in steps of 1/16. Only use steps that give whole pixels.
        int sixteenths = std::min(viewW * 16 / gWidth, viewH * 16 / gHeight);
        while ((gWidth * sixteenths) % 16 != 0 || (gHeight * sixteenths) % 16 != 0) {
            sixteenths--;
        }
        gameW = gWidth * sixteenths / 16;
        gameH = gHeight * sixteenths / 16;
#else
        return false; // fractional fit: let Gfx use its scaler
#endif
    }
    const int viewX = (viewW - gameW) / 2;
    const int viewY = (viewH - gameH) / 2;
    const gfx::Rect viewGameRect { viewX, viewY, viewX + gameW, viewY + gameH };
    gHwFbViewGameRect = viewGameRect;
    const gfx::Rect panelGameRect = viewRectToPanel(viewGameRect, panelW, panelH, rotation);
    gPanelWidth = panelW;
    gPanelHeight = panelH;
    gHwFbPanelW = panelW;
    gHwFbPanelH = panelH;
    gRotationTurns = rotation;
    gViewWidth = viewW;
    gViewHeight = viewH;
    gFrameRect = panelGameRect;
    gPresentWidth = gWidth;
    gPresentHeight = gHeight;
    const TouchLayout panelLayout = computeTouchLayout(viewW, viewH, &viewGameRect);
    gTouchPanelOverlay = panelLayout.sideMargins;
    if (gTouchPanelOverlay) {
        applyTouchLayout(viewW, viewH, &viewGameRect);
        alignHwFbOverlappingControlsToSource(viewGameRect, gWidth, gHeight);
    } else {
        applyTouchLayout(gWidth, gHeight, nullptr);
    }

    void* fb0 = nullptr;
    void* fb1 = nullptr;
    display_get_frame_buffer(display, 0, &fb0);
    display_get_frame_buffer(display, 1, &fb1);
    if (fb0 == nullptr || fb1 == nullptr) {
        return false;
    }
    gHwFbBuffers[0] = fb0;
    gHwFbBuffers[1] = fb1;
    for (int i = 0; i < 2; i++) {
        gHwFbViews[i] = pixel_buffer_wrap(gHwFbBuffers[i], DISPLAY_COLOR_FORMAT_RGB565, panelW, panelH, 0);
        if (gHwFbViews[i] == nullptr) {
            releaseHwFbResources();
            return false;
        }
        std::memset(gHwFbBuffers[i], 0, static_cast<size_t>(panelW) * panelH * sizeof(uint16_t));
        pixel_buffer_msync(gHwFbViews[i], 0, 0, panelW, panelH);
    }

    const MemoryPolicy framePolicy = { 0, MEMORY_CAPABILITY_EXTERNAL, 64 };
    for (int i = 0; i < 2; i++) {
        // Extra padding: a core may legally render one row past its visible height into the
        // handed-out slot (gpSP's screen contract is 161 rows for a 160-row frame).
        gHwFbSrcFrames[i] = static_cast<uint16_t*>(
            memory_alloc_with_policy(static_cast<size_t>(gWidth) * gHeight * sizeof(uint16_t) + 1024u, &framePolicy));
        if (gHwFbSrcFrames[i] != nullptr) {
            gHwFbSrcViews[i] = pixel_buffer_wrap(gHwFbSrcFrames[i], DISPLAY_COLOR_FORMAT_RGB565, gWidth, gHeight, 0);
        }
        if (gHwFbSrcFrames[i] == nullptr || gHwFbSrcViews[i] == nullptr) {
            releaseHwFbResources();
            return false;
        }
    }
    const size_t rowWidth = static_cast<size_t>(std::max(panelGameRect.width(), panelGameRect.height()));
    const MemoryPolicy rowPolicy = { 0, MEMORY_CAPABILITY_INTERNAL, 4 };
    gHwFbRow = static_cast<uint16_t*>(memory_alloc_with_policy(rowWidth * sizeof(uint16_t), &rowPolicy));
    if (gHwFbRow == nullptr) {
        releaseHwFbResources();
        return false;
    }
    for (int i = 0; i < 2; i++) {
        gHwFbSrcFree[i] = xSemaphoreCreateBinary();
        if (gHwFbSrcFree[i] == nullptr) {
            releaseHwFbResources();
            return false;
        }
        xSemaphoreGive(gHwFbSrcFree[i]);
    }
    gHwFbQueue = xQueueCreate(2, sizeof(HwFbJob));
    gHwFbStopped = xSemaphoreCreateBinary();
    if (gHwFbQueue == nullptr || gHwFbStopped == nullptr) {
        releaseHwFbResources();
        return false;
    }
    gHwFbDstX = panelGameRect.x0;
    gHwFbDstY = panelGameRect.y0;
    gHwFbDstW = panelGameRect.width();
    gHwFbDstH = panelGameRect.height();
    gHwFbScale = scale;
#if RG_HAS_PPA
    {
        ppa_client_config_t client_config = {
            .oper_type = PPA_OPERATION_SRM,
            .max_pending_trans_num = 1,
            .data_burst_length = PPA_DATA_BURST_LENGTH_128,
            .flags = { .allow_pd = 0 },
        };
        ppa_client_handle_t client = nullptr;
        if (ppa_register_client(&client_config, &client) == ESP_OK) {
            gHwFbPpaClient = client;
        } else if (gameW != gWidth * scale) {
            releaseHwFbResources();
            return false; // the CPU compose only does integer scales
        } else {
            LOG_W(TAG, "hwfb PPA client unavailable; using CPU compose");
        }
    }
#endif
    gHwFbNextSlot = 0;
    gHwFbNextFb = 0;
    gHwFbAcquiredSlot = -1;
    gHwFbDropped.store(0, std::memory_order_relaxed);
    gHwFbStop.store(false, std::memory_order_relaxed);
    gHwFbDisplay = display;
#ifdef ESP_PLATFORM
    const int workerCore = 0;
    TaskHandle_t task = nullptr;
    if (xTaskCreatePinnedToCoreWithCaps(hwFbPresentTask, "retrolab_hwfb", 4096, nullptr, 5, &task, workerCore, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS &&
        xTaskCreatePinnedToCoreWithCaps(hwFbPresentTask, "retrolab_hwfb", 4096, nullptr, 5, &task, workerCore, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        task = nullptr;
    }
#else
    TaskHandle_t task = nullptr;
#endif
    if (task == nullptr) {
        gHwFbDisplay = nullptr;
        releaseHwFbResources();
        return false;
    }
    gHwFbTask = task;
    LOG_I(TAG, "Hardware framebuffer present: %dx%d at %d,%d scale %.2f on %dx%d (rotation %d), overlay %s",
          gameW, gameH, viewX, viewY, static_cast<double>(gameW) / gWidth, panelW, panelH, rotation,
          gTouchPanelOverlay ? "panel margins" : "frame overlay");
    return true;
}

} // namespace retrolab_hal
