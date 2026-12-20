// SPDX-License-Identifier: GPL-3.0-or-later
#include "LvglTextInput.h"

#include <lvgl/devices/keyboard.h>
#include <lvgl/lvgl.h>

#include <algorithm>
#include <cstdio>

namespace maps {

void LvglTextInput::attach(lv_obj_t* parent, lv_obj_t* mapImage) {
    root = parent;
    image = mapImage;
    textarea = nullptr;
    if (wanted) {
        createLocked();
        showLocked();
    }
}

void LvglTextInput::detach() {
    // What was typed since the last poll is kept for the textarea that is built again
    if (textarea != nullptr) {
        snprintf(text, sizeof(text), "%s", lv_textarea_get_text(textarea));
    }
    // The window manager deletes the textarea with the window: the keyboard must not type into it
    lv_obj_t* keyboard = keyboardLocked();
    if (textarea != nullptr && keyboard != nullptr && lv_keyboard_get_textarea(keyboard) == textarea) {
        lvgl_software_keyboard_hide(lvgl_software_keyboard_get_last());
        lv_keyboard_set_textarea(keyboard, nullptr);
    }
    root = nullptr;
    image = nullptr;
    textarea = nullptr;
}

lv_obj_t* LvglTextInput::keyboardLocked() const {
    LvglSoftwareKeyboard* keyboard = lvgl_software_keyboard_get_last();
    return keyboard != nullptr ? keyboard->object : nullptr;
}

void LvglTextInput::createLocked() {
    if (root == nullptr || textarea != nullptr) {
        return;
    }
    // Not seen and not touched: the map draws the field
    textarea = lv_textarea_create(root);
    lv_textarea_set_one_line(textarea, true);
    lv_obj_set_size(textarea, 1, 1);
    lv_obj_set_pos(textarea, 0, 0);
    lv_obj_set_style_opa(textarea, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_clickable(textarea, false);
    lv_textarea_set_text(textarea, text);
    lv_obj_add_event_cb(textarea, onReady, LV_EVENT_READY, this);
    lv_obj_add_event_cb(textarea, onCancel, LV_EVENT_CANCEL, this);
}

void LvglTextInput::showLocked() {
    lv_obj_t* keyboard = keyboardLocked();
    if (textarea == nullptr || keyboard == nullptr) {
        return;
    }
    if (lv_obj_is_hidden(keyboard) || lv_keyboard_get_textarea(keyboard) != textarea) {
        lvgl_software_keyboard_show(lvgl_software_keyboard_get_last(), textarea);
    }
}

void LvglTextInput::show(const char* value) {
    lvgl_lock();
    if (!wanted) {
        snprintf(text, sizeof(text), "%s", value);
        wanted = true;
        readyPending = false;
        cancelPending = false;
        if (textarea != nullptr) {
            lv_textarea_set_text(textarea, text);
        }
    }
    createLocked();
    showLocked();
    lvgl_unlock();
}

void LvglTextInput::hide() {
    lvgl_lock();
    wanted = false;
    if (textarea != nullptr) {
        lv_obj_t* keyboard = keyboardLocked();
        if (keyboard != nullptr && lv_keyboard_get_textarea(keyboard) == textarea) {
            lvgl_software_keyboard_hide(lvgl_software_keyboard_get_last());
            lv_keyboard_set_textarea(keyboard, nullptr);
        }
        lv_obj_delete(textarea);
        textarea = nullptr;
    }
    lvgl_unlock();
}

void LvglTextInput::setText(const char* value) {
    lvgl_lock();
    snprintf(text, sizeof(text), "%s", value);
    if (textarea != nullptr) {
        lv_textarea_set_text(textarea, text);
    }
    lvgl_unlock();
}

void LvglTextInput::poll(char* out, size_t size, bool& ready, bool& cancelled) {
    lvgl_lock();
    if (textarea != nullptr) {
        snprintf(text, sizeof(text), "%s", lv_textarea_get_text(textarea));
    }
    snprintf(out, size, "%s", text);
    ready = readyPending;
    cancelled = cancelPending;
    readyPending = false;
    cancelPending = false;
    lvgl_unlock();
}

int LvglTextInput::visibleRows(int frameHeight) {
    lvgl_lock();
    int rows = frameHeight;
    lv_obj_t* keyboard = keyboardLocked();
    if (wanted && image != nullptr && keyboard != nullptr && !lv_obj_is_hidden(keyboard)) {
        lv_obj_update_layout(keyboard);
        lv_area_t keyboardArea;
        lv_area_t imageArea;
        lv_obj_get_coords(keyboard, &keyboardArea);
        lv_obj_get_coords(image, &imageArea);
        const int imageHeight = lv_area_get_height(&imageArea);
        if (imageHeight > 0) {
            const int covered = std::clamp(static_cast<int>(keyboardArea.y1 - imageArea.y1), 0, imageHeight);
            rows = covered * frameHeight / imageHeight;
        }
    }
    lvgl_unlock();
    return rows;
}

void LvglTextInput::onReady(lv_event_t* event) {
    static_cast<LvglTextInput*>(lv_event_get_user_data(event))->readyPending = true;
}

void LvglTextInput::onCancel(lv_event_t* event) {
    static_cast<LvglTextInput*>(lv_event_get_user_data(event))->cancelPending = true;
}

} // namespace maps
