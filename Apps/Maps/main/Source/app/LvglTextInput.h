// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvgl.h>

#include <cstddef>

namespace maps {

/**
 * The system's on-screen keyboard for a text field that the map draws itself. It types into a textarea that is not
 * seen, whose text the map copies into its field. The window gets shorter while the keyboard is shown.
 *
 * The public functions are called from the app's task and take the LVGL lock. attach() and detach() are called by
 * the window manager, with the lock held.
 */
class LvglTextInput {
public:
    static constexpr size_t TEXT_SIZE = 128;

    void attach(lv_obj_t* root, lv_obj_t* image);
    void detach();

    /** Shows the keyboard for a field with text, or shows it again after the keyboard's OK hid it. */
    void show(const char* text);
    void hide();
    bool isShown() const { return wanted; }
    /** The field changed by other means than typing. */
    void setText(const char* text);
    /** The text typed so far, and whether OK or the close key were pressed since the last call. */
    void poll(char* text, size_t size, bool& ready, bool& cancelled);
    /** Rows of a frame of frameHeight that the keyboard leaves visible at the top. */
    int visibleRows(int frameHeight);

private:
    static void onReady(lv_event_t* event);
    static void onCancel(lv_event_t* event);
    void createLocked();
    void showLocked();
    lv_obj_t* keyboardLocked() const;

    lv_obj_t* root = nullptr;
    lv_obj_t* image = nullptr;
    lv_obj_t* textarea = nullptr;
    bool wanted = false;
    /** Written by the LVGL callbacks, read with the lock held */
    bool readyPending = false;
    bool cancelPending = false;
    /** The text to fill a textarea with that is built again */
    char text[TEXT_SIZE] = "";
};

} // namespace maps
