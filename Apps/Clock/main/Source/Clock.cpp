// SPDX-License-Identifier: GPL-3.0-or-later
#include "ClockSettings.h"

#include <AppLocalisation.h>
#include "ClockUi.h"

#include <app/event.h>
#include <app/scheduler.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/check.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>

#include <lvgl.h>

namespace {

constexpr uint32_t REFRESH_PERIOD_MS = 1000;

void onRefresh(lv_timer_t* timer) {
    auto* context = static_cast<clockapp::Context*>(lv_timer_get_user_data(timer));
    clockapp::refreshClock(context);
}

void clockCreateWidgets(lv_obj_t* parent, clockapp::Context* context) {
    clockapp::buildUi(context, parent);
    context->timer = lv_timer_create(onRefresh, REFRESH_PERIOD_MS, context);
}

void clockDestroyWidgets(lv_event_t* event) {
    auto* context = static_cast<clockapp::Context*>(lv_event_get_user_data(event));
    if (context->timer != nullptr) {
        lv_timer_delete(context->timer);
        context->timer = nullptr;
    }
    clockapp::destroyUi(context);
}

}

extern "C" int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    AppInstanceId appInstanceId = app_scheduler_current_app_id();
    app_l10n_open("tactility.clock");

    clockapp::Context context {};
    context.appInstanceId = appInstanceId;
    context.analog = clockapp::loadAnalogMode();

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);

    context.eventGroup = &eventGroup;
    check(task_event_group_claim_bit(&eventGroup, &context.menuBit) == ERROR_NONE);

    AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &eventGroup) == ERROR_NONE);

    WindowId window = 0;
    // Without a window the app has no way to close, so it ends
    bool shouldClose = window_manager_open(appInstanceId, &eventGroup, &window, nullptr) != ERROR_NONE;
    while (!shouldClose) {
        uint32_t flags = 0;
        task_event_group_wait_any(&eventGroup, &flags, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            if (content.is_new) {
                clockCreateWidgets(content.root, &context);
                lv_obj_add_event_cb(content.root, clockDestroyWidgets, LV_EVENT_DELETE, &context);
            }
            window_manager_end(window);
        }

        if ((flags & context.menuBit) != 0) {
            clockapp::applyMenuChoice(&context);
        }

        AppEvent event {};
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                shouldClose = true;
                break;
            }
        }
    }

    window_manager_close(window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_release_bit(&eventGroup, context.menuBit);
    task_event_group_destruct(&eventGroup);

    app_l10n_close();
    return 0;
}
