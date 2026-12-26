// SPDX-License-Identifier: GPL-3.0-or-later
#include "LvglOutput.h"

#include "../platform/Platform.h"

#include <lvgl/devices/pointer.h>
#include <lvgl/lvgl.h>
// For lv_indev_t::enabled: LVGL has no getter for it
#include <src/indev/lv_indev_private.h>
#include <lvgl/ppa.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/drivers/display.h>

#include <tactility/freertos/freertos.h>
#include <tactility/memory.h>
#ifdef ESP_PLATFORM
#include <soc/soc_caps.h>
#endif
#if defined(ESP_PLATFORM) && defined(SOC_PPA_SUPPORTED) && SOC_PPA_SUPPORTED
#include <driver/ppa.h>
#define MAPS_HAS_PPA 1
#else
#define MAPS_HAS_PPA 0
#endif

#include <algorithm>
#include <cstring>

namespace maps {

namespace {

/** How long readTouch waits for the LVGL lock before it keeps the last touch state. */
constexpr uint32_t TOUCH_LOCK_TICKS = pdMS_TO_TICKS(5);
/** How often LvglInput looks for new LVGL keyboards and mice (a trackball switched between its modes). */
constexpr uint32_t TAKE_INTERVAL_MS = 500;
/** The PPA writes whole cache lines of external memory (L1 and L2): its target buffers start and end on these. */
constexpr size_t PPA_ALIGNMENT = 128;

/** A block of external memory (PSRAM when there is some) that starts on a multiple of alignment. */
void* externalAlloc(size_t size, size_t alignment) {
    const MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = alignment };
    return memory_alloc_with_policy(size, &policy);
}

/** The image is the map: no scrolling, no focus, no gestures for the screen behind it. */
void configureMapImage(lv_obj_t* image) {
    lv_obj_set_clickable(image, true);
    lv_obj_set_scrollable(image, false);
    lv_obj_set_scroll_chain(image, false);
    lv_obj_set_click_focusable(image, false);
    lv_obj_set_gesture_bubble(image, false);
    lv_obj_set_scroll_on_focus(image, false);
}

} // namespace

LvglOutput::~LvglOutput() {
    end();
}

bool LvglOutput::begin(Device* displayDevice, AppInstanceId app, int renderPercent) {
    const DisplayColorFormat format = display_get_color_format(displayDevice);
    monochrome = format == DISPLAY_COLOR_FORMAT_MONOCHROME || format == DISPLAY_COLOR_FORMAT_GRAYSCALE8;
    menu.setApp(app);
    task_event_group_construct(&eventGroup);
    if (window_manager_open(app, &eventGroup, &window, nullptr) != ERROR_NONE) {
        window = 0;
        task_event_group_destruct(&eventGroup);
        logError("LVGL window not created");
        return false;
    }
    // The size of the image is needed below
    update();
    lvgl_lock();
    if (image != nullptr) {
        lv_obj_update_layout(lv_screen_active());
        frameWidth = lv_obj_get_content_width(lv_obj_get_parent(image));
        frameHeight = lv_obj_get_content_height(lv_obj_get_parent(image));
        displayDpi = static_cast<int>(lv_display_get_dpi(lv_obj_get_display(image)));
    }
    lvgl_unlock();
    if (frameWidth <= 0 || frameHeight <= 0) {
        logError("LVGL window has no size");
        return false;
    }
    lvgl_lock();
    if (image != nullptr) {
        lv_obj_set_size(image, frameWidth, frameHeight);
    }
    lvgl_unlock();
    renderWidth = frameWidth;
    renderHeight = frameHeight;
    ppaSupported = MAPS_HAS_PPA && lvgl_ppa_is_supported() && !monochrome;
    if (renderPercent <= 0) {
        renderPercent = defaultRenderPercent();
    }
    const bool scaled = ppaSupported && renderPercent < 100 && startPpa(renderPercent);
    const size_t bytes = static_cast<size_t>(frameWidth) * frameHeight * sizeof(uint16_t);
    for (int i = 0; i < 2; i++) {
        // The PPA writes into these when it scales the map up: whole cache lines
        buffers[i] = static_cast<uint16_t*>(scaled ? externalAlloc((bytes + PPA_ALIGNMENT - 1) / PPA_ALIGNMENT * PPA_ALIGNMENT, PPA_ALIGNMENT)
                                                   : largeAlloc(bytes));
        if (buffers[i] == nullptr) {
            logError("No memory for the LVGL frames");
            return false;
        }
        memset(buffers[i], 0, bytes);
        lv_image_dsc_t& descriptor = descriptors[i];
        descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
        descriptor.header.cf = LV_COLOR_FORMAT_RGB565;
        descriptor.header.w = static_cast<uint32_t>(frameWidth);
        descriptor.header.h = static_cast<uint32_t>(frameHeight);
        descriptor.header.stride = static_cast<uint32_t>(frameWidth) * sizeof(uint16_t);
        descriptor.data = reinterpret_cast<const uint8_t*>(buffers[i]);
        descriptor.data_size = static_cast<uint32_t>(bytes);
    }
    lvgl_lock();
    setSource();
    lvgl_unlock();
    if (scaled) {
        logInfo("Display %dx%d at %d dpi, map drawn at %dx%d and scaled up %.4gx by the PPA", frameWidth, frameHeight, displayDpi, renderWidth,
            renderHeight, static_cast<double>(ppaScale));
    } else {
        logInfo("Display %dx%d at %d dpi, LVGL image with 2 frames", frameWidth, frameHeight, displayDpi);
    }
    return true;
}

void LvglOutput::end() {
    menu.hide();
    keyboard.hide();
    if (window != 0) {
        window_manager_close(window);
        window = 0;
        task_event_group_destruct(&eventGroup);
    }
    const bool scaled = renderBuffer != nullptr;
    for (auto*& buffer : buffers) {
        if (scaled) {
            memory_free(buffer);
        } else {
            largeFree(buffer);
        }
        buffer = nullptr;
    }
    stopPpa();
}

int LvglOutput::defaultRenderPercent() const {
    if (!ppaSupported) {
        return 100;
    }
    const int shorter = frameWidth < frameHeight ? frameWidth : frameHeight;
    return shorter >= 720 ? 50 : (shorter >= 480 ? 75 : 100);
}

bool LvglOutput::startPpa(int renderPercent) {
#if MAPS_HAS_PPA
    // The PPA scales by sixteenths: 50 % is 2x, 75 % is 21/16 (the nearest), and the frame is as large as that fills
    ppaScale = renderPercent <= 50 ? 2.0f : 21.0f / 16.0f;
    renderWidth = static_cast<int>(frameWidth / ppaScale);
    renderHeight = static_cast<int>(frameHeight / ppaScale);
    renderBuffer = static_cast<uint16_t*>(externalAlloc(static_cast<size_t>(renderWidth) * renderHeight * sizeof(uint16_t), 0));
    ppa_client_config_t config {};
    config.oper_type = PPA_OPERATION_SRM;
    config.max_pending_trans_num = 1;
    config.data_burst_length = PPA_DATA_BURST_LENGTH_128;
    ppa_client_handle_t client = nullptr;
    if (renderBuffer == nullptr || ppa_register_client(&config, &client) != ESP_OK) {
        logError("Render scale %d %%: no PPA or memory, the map is drawn at full size", renderPercent);
        stopPpa();
        return false;
    }
    ppaClient = client;
    memset(renderBuffer, 0, static_cast<size_t>(renderWidth) * renderHeight * sizeof(uint16_t));
    return true;
#else
    (void)renderPercent;
    return false;
#endif
}

void LvglOutput::stopPpa() {
#if MAPS_HAS_PPA
    if (ppaClient != nullptr) {
        ppa_unregister_client(static_cast<ppa_client_handle_t>(ppaClient));
        ppaClient = nullptr;
    }
#endif
    memory_free(renderBuffer);
    renderBuffer = nullptr;
    renderWidth = frameWidth;
    renderHeight = frameHeight;
    ppaScale = 1.0f;
}

bool LvglOutput::scaleUp(uint16_t* target) {
#if MAPS_HAS_PPA
    // The scaled frame lands centred; the strip of a pixel or two it cannot fill stays as it was (black)
    const auto outWidth = static_cast<uint32_t>(renderWidth * ppaScale);
    const auto outHeight = static_cast<uint32_t>(renderHeight * ppaScale);
    ppa_srm_oper_config_t config {};
    config.in.buffer = renderBuffer;
    config.in.pic_w = static_cast<uint32_t>(renderWidth);
    config.in.pic_h = static_cast<uint32_t>(renderHeight);
    config.in.block_w = static_cast<uint32_t>(renderWidth);
    config.in.block_h = static_cast<uint32_t>(renderHeight);
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = target;
    config.out.buffer_size = static_cast<uint32_t>((static_cast<size_t>(frameWidth) * frameHeight * sizeof(uint16_t) + PPA_ALIGNMENT - 1) /
        PPA_ALIGNMENT * PPA_ALIGNMENT);
    config.out.pic_w = static_cast<uint32_t>(frameWidth);
    config.out.pic_h = static_cast<uint32_t>(frameHeight);
    config.out.block_offset_x = (static_cast<uint32_t>(frameWidth) - std::min(outWidth, static_cast<uint32_t>(frameWidth))) / 2;
    config.out.block_offset_y = (static_cast<uint32_t>(frameHeight) - std::min(outHeight, static_cast<uint32_t>(frameHeight))) / 2;
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
    config.scale_x = ppaScale;
    config.scale_y = ppaScale;
    config.mode = PPA_TRANS_MODE_BLOCKING;
    const esp_err_t result = ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(ppaClient), &config);
    if (result != ESP_OK) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logError("PPA scale failed: %d", static_cast<int>(result));
        }
        return false;
    }
    return true;
#else
    (void)target;
    return false;
#endif
}

void LvglOutput::present() {
    if (buffers[0] == nullptr) {
        return;
    }
    if (renderBuffer != nullptr) {
        // Into the image buffer LVGL is not showing, outside the LVGL lock: the PPA works while LVGL draws
        if (!scaleUp(buffers[1 - shown])) {
            // That buffer holds an old or no frame: the shown one stays
            return;
        }
    }
    lvgl_lock();
    // LVGL draws under this lock, so once the source changed it never reads the other buffer again
    shown = 1 - shown;
    setSource();
    lvgl_unlock();
}

void LvglOutput::setSource() {
    if (image == nullptr || buffers[0] == nullptr) {
        return;
    }
    lv_image_set_src(image, &descriptors[shown]);
    lv_obj_invalidate(image);
}

bool LvglOutput::readTouch(TouchState& state) {
    if (lvgl_try_lock(TOUCH_LOCK_TICKS)) {
        lastTouch.count = 0;
        lv_indev_t* pointer = lvgl_pointer_get_default();
        if (image != nullptr && pointer != nullptr && mapSlots != 0) {
            lv_area_t area;
            lv_obj_get_coords(image, &area);
            LvglPointerTouch touches[LVGL_POINTER_MAX_SLOTS];
            const uint8_t count = lvgl_pointer_get_touches(pointer, touches, LVGL_POINTER_MAX_SLOTS);
            for (uint8_t i = 0; i < count && lastTouch.count < 2; i++) {
                if ((mapSlots & (1u << touches[i].slot)) == 0) {
                    continue;
                }
                // In the map's frame, which is smaller than the image when the PPA scales it up
                const int offsetX = (frameWidth - static_cast<int>(renderWidth * ppaScale)) / 2;
                const int offsetY = (frameHeight - static_cast<int>(renderHeight * ppaScale)) / 2;
                const int x = std::clamp(static_cast<int>((touches[i].point.x - area.x1 - offsetX) / ppaScale), 0, renderWidth - 1);
                const int y = std::clamp(static_cast<int>((touches[i].point.y - area.y1 - offsetY) / ppaScale), 0, renderHeight - 1);
                lastTouch.x[lastTouch.count] = static_cast<uint16_t>(x);
                lastTouch.y[lastTouch.count] = static_cast<uint16_t>(y);
                lastTouch.count++;
            }
        }
        lvgl_unlock();
    }
    state = lastTouch;
    return state.count > 0;
}

void LvglOutput::update() {
    if (window == 0 || task_event_group_wait_any(&eventGroup, nullptr, 0) != ERROR_NONE) {
        return;
    }
    WindowContent content {};
    if (window_manager_begin(window, &content)) {
        if (content.is_new) {
            build(content.root);
        }
        window_manager_end(window);
    }
}

void LvglOutput::build(lv_obj_t* root) {
    lv_obj_set_style_pad_all(root, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(root, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(root, false);
    lv_obj_add_event_cb(root, onWindowDeleted, LV_EVENT_DELETE, this);
    image = lv_image_create(root);
    // The frame's size: the image stays put when the window gets shorter for the on-screen keyboard
    if (frameWidth > 0 && frameHeight > 0) {
        lv_obj_set_size(image, frameWidth, frameHeight);
    } else {
        lv_obj_set_size(image, LV_PCT(100), LV_PCT(100));
    }
    configureMapImage(image);
    lv_obj_add_event_cb(image, onPointerEvent, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(image, onPointerEvent, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(image, onPointerEvent, LV_EVENT_PRESS_LOST, this);
    mapSlots = 0;
    setSource();
    menu.attach(root);
    keyboard.attach(root, image);
}

void LvglOutput::onWindowDeleted(lv_event_t* event) {
    auto* self = static_cast<LvglOutput*>(lv_event_get_user_data(event));
    self->keyboard.detach();
    self->menu.detach();
    self->image = nullptr;
    self->mapSlots = 0;
}

void LvglOutput::onPointerEvent(lv_event_t* event) {
    auto* self = static_cast<LvglOutput*>(lv_event_get_user_data(event));
    const int8_t slot = lvgl_pointer_get_slot_index(lv_event_get_indev(event));
    if (slot < 0) {
        return;
    }
    const uint32_t bit = 1u << slot;
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        self->mapSlots |= bit;
    } else {
        self->mapSlots &= ~bit;
    }
}

// ---------------------------------------------------------------------------------------------------------------

void LvglInput::begin() {
    Input::begin();
    lvgl_lock();
    takeLvglDevices();
    lvgl_unlock();
}

void LvglInput::end() {
    lvgl_lock();
    releaseLvglDevices();
    lvgl_unlock();
    Input::end();
}

void LvglInput::releaseLvglDevices() {
    // Only the devices that still exist: a trackball that switched modes deleted its old one
    for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr; indev = lv_indev_get_next(indev)) {
        if (std::find(taken, taken + takenCount, indev) != taken + takenCount) {
            lv_indev_enable(indev, true);
        }
    }
    takenCount = 0;
}

void LvglInput::setUiActive(bool active) {
    if (active == uiActive) {
        return;
    }
    uiActive = active;
    lvgl_lock();
    if (active) {
        releaseLvglDevices();
    } else {
        takeLvglDevices();
    }
    lvgl_unlock();
}

int LvglInput::readKeys(KeyEvent* events, int maxEvents) {
    // Not waiting for LVGL while it draws: the keys are read every loop pass, the next pass tries again
    if (!uiActive && nowMs() - lastTakeMs >= TAKE_INTERVAL_MS && lvgl_try_lock(0)) {
        takeLvglDevices();
        lvgl_unlock();
    }
    return Input::readKeys(events, maxEvents);
}

void LvglInput::takeLvglDevices() {
    lastTakeMs = nowMs();
    // Devices that are gone (a trackball that switched modes deletes its old one) are forgotten: their address can
    // come back as another device, and their slot is free again
    int kept = 0;
    for (int i = 0; i < takenCount; i++) {
        bool live = false;
        for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr && !live; indev = lv_indev_get_next(indev)) {
            live = indev == taken[i];
        }
        if (live) {
            taken[kept++] = taken[i];
        }
    }
    takenCount = kept;
    for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr; indev = lv_indev_get_next(indev)) {
        const lv_indev_type_t type = lv_indev_get_type(indev);
        // Touch slots stay: the map's touches come through them
        const bool mouse = type == LV_INDEV_TYPE_POINTER && lvgl_pointer_get_slot_index(indev) < 0;
        if (!mouse && type != LV_INDEV_TYPE_KEYPAD && type != LV_INDEV_TYPE_ENCODER) {
            continue;
        }
        // Disabled: taken already, or by someone else, whose choice stays. An enabled device in the list is a new
        // device at an old one's address: it is disabled again.
        if (!indev->enabled) {
            continue;
        }
        const bool known = std::find(taken, taken + takenCount, indev) != taken + takenCount;
        if (!known && takenCount >= MAX_TAKEN) {
            continue;
        }
        lv_indev_enable(indev, false);
        if (!known) {
            taken[takenCount++] = indev;
        }
    }
}

} // namespace maps
