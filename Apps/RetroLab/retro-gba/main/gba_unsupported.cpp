// SPDX-License-Identifier: GPL-3.0-only
/* Game Boy Advance is currently P4/host-only. On S3 this small binary keeps the package manifest
 * uniform and explains why a .gba file can't be opened. The launcher hides the GBA tab there. */
#include <app/event.h>
#include <app/scheduler.h>

#include <lvgl.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/log.h>

static void createWidgets(lv_obj_t* parent, void* userData) {
    lv_obj_t* toolbar = window_manager_toolbar_create(parent, *static_cast<AppInstanceId*>(userData), "Game Boy Advance");
    lv_obj_align(toolbar, LV_ALIGN_TOP_MID, 0, 0);

    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(label, LV_PCT(90));
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(label, "Game Boy Advance games are not supported on this device.");
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
}

extern "C" int main(int, char**) {
    LOG_W("RetroLabGBA", "Game Boy Advance is not supported on ESP32-S3 in this build");

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);
    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE);

    AppInstanceId appInstanceId = app_scheduler_current_app_id();
    const WindowId window = window_manager_create(appInstanceId, createWidgets, &appInstanceId);

    bool shouldClose = false;
    while (!shouldClose) {
        task_event_group_wait_any(&eventGroup, nullptr, portMAX_DELAY);
        AppEvent event;
        while (!shouldClose && app_event_poll(&subscription, &event) == ERROR_NONE) {
            shouldClose = event.type == APP_EVENT_CLOSE;
        }
    }

    window_manager_remove(window);
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_destruct(&eventGroup);
    return 1;
}
