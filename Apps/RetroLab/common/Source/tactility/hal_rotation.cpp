// SPDX-License-Identifier: GPL-3.0-only
/* hal_rotation.cpp: part of the Retro Lab Tactility HAL. */
#include <retrolab/hal.h>

#include <lvgl/lvgl.h>
#include <lvgl/module.h>
#include <tactility/device.h>
#include <tactility/drivers/display.h>
#include <tactility/module.h>

#include <cstdio>

// LVGL's rotation of the display (0-3), or -1 when it is unknown or done by the panel.
static int gUserRotation = -1;

void rg_hal_detect_rotation(int argc, char** argv) {
    gUserRotation = -1;
    for (int i = 1; i < argc; i++) {
        if (std::sscanf(argv[i], "--rotation=%d", &gUserRotation) == 1) {
            return;
        }
    }
    Device* display = nullptr;
    if (!module_is_started(&lvgl_module) ||
        device_get_first_active_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) {
        return;
    }
    // LVGL reconfigures panels that rotate in hardware. The others keep their native orientation.
    const bool hardwareRotation = display_has_capability(display, DISPLAY_CAPABILITY_CAP_SWAP_XY) &&
        display_has_capability(display, DISPLAY_CAPABILITY_CAP_MIRROR);
    device_put(display);
    if (hardwareRotation) {
        return;
    }
    lvgl_lock();
    lv_display_t* lvglDisplay = lv_display_get_default();
    if (lvglDisplay != nullptr) {
        gUserRotation = static_cast<int>(lv_display_get_rotation(lvglDisplay));
    }
    lvgl_unlock();
}

int rg_hal_get_view_rotation(int panel_width, int panel_height) {
    const int landscape = panel_width < panel_height ? 1 : 0;
    // A user with a portrait view gets the default landscape view
    return gUserRotation >= 0 && gUserRotation <= 3 && (gUserRotation & 1) == landscape ? gUserRotation : landscape;
}

const char* rg_hal_get_rotation_argument(void) {
    static char argument[24];
    std::snprintf(argument, sizeof(argument), "--rotation=%d", gUserRotation);
    return argument;
}
