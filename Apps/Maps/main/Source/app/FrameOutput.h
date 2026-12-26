// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace maps {

class LvglMenu;
class LvglTextInput;

/**
 * Where the map's frames go: into an LVGL image (LvglOutput). The output owns the frame buffers: the map draws a whole frame of width() x height() RGB565 pixels
 * into drawBuffer() and hands it to present().
 */
class FrameOutput {
public:
    virtual ~FrameOutput() = default;

    virtual void end() = 0;

    /** The buffer to draw the next frame into. */
    virtual uint16_t* drawBuffer() = 0;
    /** The last frame that was presented, for screenshots. */
    virtual const uint16_t* shownBuffer() const = 0;
    /**
     * Shows the frame in drawBuffer(). Afterwards drawBuffer() can be another buffer: every frame is drawn whole,
     * so the map never reads back what it drew before.
     */
    virtual void present() = 0;
    /** Called in every pass of the map's loop, for output that has work of its own to do. */
    virtual void update() {}

    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual bool isMonochrome() const = 0;
    /** For the log and the About page. */
    virtual const char* name() const = 0;
    /** The menus as LVGL widgets, when the output has them; otherwise the map draws its own. */
    virtual LvglMenu* lvglMenu() { return nullptr; }
    /** The system's on-screen keyboard for the map's text fields, when the output has one. */
    virtual LvglTextInput* textInput() { return nullptr; }
    /** Dots per inch of the frame (lower than the display's when it is drawn smaller and scaled up), 0 when unknown. */
    virtual int dpi() const { return 0; }
    /** Whether the frame can be drawn below the screen's resolution and scaled up (Settings::renderScale). */
    virtual bool canScale() const { return false; }
    /** The render scale in percent when Settings::renderScale is 0 (the default). */
    virtual int defaultRenderPercent() const { return 100; }
    /** Whether this frame is drawn smaller than the screen and scaled up: the system's fonts are then too large for it. */
    virtual bool isScaledUp() const { return false; }
};

} // namespace maps
