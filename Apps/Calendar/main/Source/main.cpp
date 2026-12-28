#include "CalendarApp.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/scheduler.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/check.h>

#include <memory>

extern "C" int main(int argc, char* argv[]) {
    AppL10nScope l10n("tactility.calendar");
    (void)argc;
    (void)argv;

    auto context = std::make_unique<CalendarContext>();
    snprintf(context->status, sizeof(context->status), "%s", tr("Configure a CalDAV calendar to get started."));
    context->appInstanceId = app_scheduler_current_app_id();

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);
    context->eventGroup = &eventGroup;

    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE);
    check(task_event_group_claim_bit(&eventGroup, &context->requestBit) == ERROR_NONE);

    calendarLoadSettings(context.get());
    calendarLoadCachedEvents(context.get());
    // Without a window the app has no way to close, so it ends
    bool shouldClose = window_manager_open(context->appInstanceId, &eventGroup, &context->window, nullptr) != ERROR_NONE;
    while (!shouldClose) {
        task_event_group_wait_any(&eventGroup, nullptr, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(context->window, &content)) {
            if (content.is_new) {
                calendarCreateWidgets(content.root, context.get());
                lv_obj_add_event_cb(content.root, calendarDestroyWidgets, LV_EVENT_DELETE, context.get());
            }
            window_manager_end(context->window);
        }

        AppEvent event {};
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                shouldClose = true;
                break;
            }
        }

        if (!shouldClose) {
            calendarProcessRequests(context.get());
        }
    }

    window_manager_close(context->window);
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_release_bit(&eventGroup, context->requestBit);
    task_event_group_destruct(&eventGroup);
    return 0;
}
