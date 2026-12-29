// SPDX-License-Identifier: GPL-3.0-only
/* Game Boy Advance is not available on ESP32-S3. There this small binary keeps the package manifest
 * uniform and explains why a .gba file can't be opened. The launcher hides the GBA tab there. */
#include <app/event.h>
#include <app/scheduler.h>

#include <lvgl.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/log.h>

static void createWidgets(lv_obj_t* parent, AppInstanceId appInstanceId) {
    lv_obj_t* toolbar = window_manager_toolbar_create(parent, appInstanceId, "Game Boy Advance");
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

    const AppInstanceId appInstanceId = app_scheduler_current_app_id();
    WindowId window = 0;
    // Without a window the app has no way to close, so it ends
    bool shouldClose = window_manager_open(appInstanceId, &eventGroup, &window, nullptr) != ERROR_NONE;
    while (!shouldClose) {
        task_event_group_wait_any(&eventGroup, nullptr, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            if (content.is_new) {
                createWidgets(content.root, appInstanceId);
            }
            window_manager_end(window);
        }

        AppEvent event;
        while (!shouldClose && app_event_poll(&subscription, &event) == ERROR_NONE) {
            shouldClose = event.type == APP_EVENT_CLOSE;
        }
    }

    window_manager_close(window);
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_destruct(&eventGroup);
    return 1;
}
