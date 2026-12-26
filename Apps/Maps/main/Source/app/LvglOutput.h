// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "FrameOutput.h"
#include "Input.h"
#include "LvglMenu.h"
#include "LvglTextInput.h"

#include <app/instance.h>
#include <lvgl.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/device.h>

#include <cstdint>

namespace maps {

/**
 * Shows the map in an LVGL window, with LVGL running: an image below the statusbar, filling the window, whose source flips
 * between two frame buffers. The map draws the next frame into one while LVGL reads the other. Fingers pressed on the
 * image are the map's touches; fingers on widgets above it are not.
 *
 * The window manager deletes the widgets while another window covers the map, and update() builds them again when it
 * returns: every widget access is under the LVGL lock and checks that the image exists.
 */
class LvglOutput final : public FrameOutput {
public:
    ~LvglOutput() override;

    /**
     * renderPercent: 100, or 75 or 50 to draw the map smaller and have the PPA scale it up to the screen (only where
     * there is one; otherwise 100), or 0 for defaultRenderPercent().
     */
    bool begin(Device* displayDevice, AppInstanceId app, int renderPercent);
    void end() override;

    uint16_t* drawBuffer() override { return renderBuffer != nullptr ? renderBuffer : buffers[1 - shown]; }
    const uint16_t* shownBuffer() const override { return renderBuffer != nullptr ? renderBuffer : buffers[shown]; }
    void present() override;
    void update() override;

    int width() const override { return renderWidth; }
    int height() const override { return renderHeight; }
    bool isMonochrome() const override { return monochrome; }
    const char* name() const override { return "LVGL"; }
    LvglMenu* lvglMenu() override { return &menu; }
    LvglTextInput* textInput() override { return &keyboard; }
    int dpi() const override { return frameWidth > 0 ? displayDpi * renderWidth / frameWidth : displayDpi; }
    bool canScale() const override { return ppaSupported; }
    /** With a PPA: 50 when the frame's shorter side is 720 px or more, 75 from 480 px, else 100. */
    int defaultRenderPercent() const override;
    bool isScaledUp() const override { return renderBuffer != nullptr; }

    /** The fingers that pressed the map, in map coordinates. Keeps the last state when LVGL is busy. */
    bool readTouch(TouchState& state);

private:
    static void onWindowDeleted(lv_event_t* event);
    static void onPointerEvent(lv_event_t* event);
    void build(lv_obj_t* root);
    void setSource();

    uint32_t window = 0;
    /** Signaled when the window is shown or hidden. Valid while there is a window. */
    TaskEventGroup eventGroup {};
    lv_obj_t* image = nullptr;
    lv_image_dsc_t descriptors[2] {};
    uint16_t* buffers[2] = { nullptr, nullptr };
    int shown = 0;
    int frameWidth = 0;
    int frameHeight = 0;
    bool monochrome = false;
    int displayDpi = 0;
    /** The map's frame: the image's size, or smaller when the PPA scales it up (renderBuffer). */
    int renderWidth = 0;
    int renderHeight = 0;
    /** The smaller frame the map draws into; null when it draws into the image buffers directly. */
    uint16_t* renderBuffer = nullptr;
    /** Scale factor from the render frame to the image, a multiple of 1/16 (what the PPA does). */
    float ppaScale = 1.0f;
    void* ppaClient = nullptr;
    bool ppaSupported = false;
    bool startPpa(int renderPercent);
    void stopPpa();
    bool scaleUp(uint16_t* target);
    /** Bit per touch slot: the fingers that went down on the image. Changed by events, under the LVGL lock. */
    uint32_t mapSlots = 0;
    TouchState lastTouch {};
    /** After the image, so its widgets are deleted before the window goes. */
    LvglMenu menu;
    LvglTextInput keyboard;
};

/**
 * Input for the LVGL output. Keys and mice are read from their drivers as with LVGL stopped, so the map keeps its own
 * key handling, pointer and acceleration: their LVGL input devices are disabled while the map runs, and enabled again
 * at the end. Touch comes from LVGL, so the screen's widgets work with it.
 */
class LvglInput final : public Input {
public:
    explicit LvglInput(LvglOutput& output) : output(output) {}
    ~LvglInput() override { end(); }

    void begin() override;
    void end() override;
    int readKeys(KeyEvent* events, int maxEvents) override;
    bool readTouch(TouchState& state) override { return output.readTouch(state); }
    void setUiActive(bool active) override;

private:
    /** Disables the LVGL keyboards and mice that are enabled, including ones that came since the last call. Under the LVGL lock. */
    void takeLvglDevices();
    /** Enables the LVGL devices that were taken. Under the LVGL lock. */
    void releaseLvglDevices();

    static constexpr int MAX_TAKEN = 8;
    LvglOutput& output;
    lv_indev_t* taken[MAX_TAKEN] {};
    int takenCount = 0;
    uint32_t lastTakeMs = 0;
    bool uiActive = false;
};

} // namespace maps
