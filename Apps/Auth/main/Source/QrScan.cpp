// SPDX-License-Identifier: GPL-3.0-or-later
#include "QrScan.h"

#include <AppLocalisation.h>
#include <stdio.h>
#include <string.h>

#include <tactility/device.h>

#include "Inbox.h"
#include "Memory.h"
#include "Ui.h"

namespace auth {

namespace {

constexpr uint32_t FRAME_TIMEOUT_MS = 100;
// Wider frames are halved for decoding
constexpr uint32_t DECODE_WIDTH_MAX = 800;

struct Found {
    App* app;
    bool otherCode = false;
};

void onCode(const char* text, void* context) {
    auto* found = static_cast<Found*>(context);
    size_t dropped = 0;
    if (strncmp(text, "otpauth", 7) != 0 || (deliver(found->app->inbox, "", text, &dropped) <= 0 && dropped == 0)) {
        found->otherCode = true;
    }
}

}

bool QrScan::hasCamera() {
    Device* device = nullptr;
    if (device_get_first_active_by_type(&CAMERA_TYPE, &device) != ERROR_NONE) return false;
    device_put(device);
    return true;
}

bool QrScan::start() {
    Device* device = nullptr;
    if (device_get_first_active_by_type(&CAMERA_TYPE, &device) != ERROR_NONE) return false;
    if (camera_open(device, &camera) != ERROR_NONE) camera = nullptr;
    device_put(device);
    if (camera == nullptr) return false;

    lvgl_lock();
    const lv_display_rotation_t rotation = lv_display_get_rotation(lv_display_get_default());
    lvgl_unlock();
    camera_set_rotation(camera, static_cast<CameraRotation>(static_cast<int>(rotation) * 90));
    return true;
}

void QrScan::poll(App& app) {
    uint8_t* frame = nullptr;
    size_t length = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    if (camera_get_frame(camera, &frame, &length, FRAME_TIMEOUT_MS, &width, &height) != ERROR_NONE) return;

    const size_t size = static_cast<size_t>(width) * height * 2;
    if (size > capacity) {
        freePictures(app);
        pictures[0] = static_cast<uint8_t*>(allocate(size));
        pictures[1] = static_cast<uint8_t*>(allocate(size));
        capacity = pictures[0] != nullptr && pictures[1] != nullptr ? size : 0;
    }
    const bool fits = size > 0 && size <= capacity && length >= size;
    const int next = shown ^ 1;
    if (fits) memcpy(pictures[next], frame, size);
    camera_release_frame(camera);
    if (!fits) return;

    lvgl_lock();
    if (app.preview != nullptr) {
        lv_canvas_set_buffer(app.preview, pictures[next], static_cast<int32_t>(width), static_cast<int32_t>(height),
                             LV_COLOR_FORMAT_RGB565);
        shown = next;
    }
    lvgl_unlock();

    const int step = width > DECODE_WIDTH_MAX ? 2 : 1;
    uint8_t* gray = decoder.begin(static_cast<int>(width) / step, static_cast<int>(height) / step);
    if (gray == nullptr) return;
    rgb565ToGray(pictures[next], static_cast<int>(width), static_cast<int>(height), step, gray);
    Found found { &app };
    decoder.scan(onCode, &found);
    if (found.otherCode) {
        lvgl_lock();
        // The user may have left the page while the frame was decoded
        if (app.visible && app.page == Page::Scan && strcmp(app.status, tr("This QR code isn't a 2FA code.")) != 0) {
            snprintf(app.status, sizeof(app.status), "%s", tr("This QR code isn't a 2FA code."));
            showPage(&app, Page::Scan);
        }
        lvgl_unlock();
    }
}

void QrScan::freePictures(App& app) {
    // The preview must not keep a freed buffer
    lvgl_lock();
    if (app.preview != nullptr) {
        lv_obj_delete(app.preview);
        app.preview = nullptr;
        showPage(&app, app.page);
    }
    lvgl_unlock();
    for (auto*& picture : pictures) {
        if (picture != nullptr) release(picture);
        picture = nullptr;
    }
    capacity = 0;
}

void QrScan::stop(App& app) {
    if (camera != nullptr) {
        camera_close(camera);
        camera = nullptr;
    }
    freePictures(app);
}

}
