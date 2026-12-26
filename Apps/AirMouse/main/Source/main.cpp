#include "AirMouse.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/manager.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>

#include <memory>

extern "C" {

int main(int argc, char* argv[]) {
    AppL10nScope l10n("tactility.airmouse");
    AppInstanceId app_instance_id = app_scheduler_current_app_id();

    // Heap-allocated: BT event subscription/HID background work holds a raw Context* across the
    // whole app instance lifetime, well past any single stack frame here.
    auto ctx = std::make_unique<Context>();
    ctx->appInstanceId = app_instance_id;

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);
    ctx->eventGroup = &event_group;

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);
    // Wakes the loop for the BT toggle requested by an LVGL event handler.
    check(task_event_group_claim_bit(&event_group, &ctx->requestBit) == ERROR_NONE);

    // Must happen before the widgets are built and before the wait loop below makes its first
    // task_event_group_wait_any() call - see airMouseInitBt()'s doc comment.
    airMouseInitBt(ctx.get());

    // Without a window the app has no way to close, so it ends
    bool should_close = window_manager_open(app_instance_id, &event_group, &ctx->window, nullptr) != ERROR_NONE;
    while (!should_close) {
        task_event_group_wait_any(&event_group, nullptr, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(ctx->window, &content)) {
            if (content.is_new) {
                airMouseCreateWidgets(content.root, ctx.get());
            }
            window_manager_end(ctx->window);
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                should_close = true;
            }
            if (should_close) break;
        }

        airMouseProcessBtEvents(ctx.get());
        airMouseProcessRequests(ctx.get());
    }

    window_manager_close(ctx->window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    // Must unsubscribe from the BT event group (inside airMouseTeardown()) before destructing it
    // below - releasing a subscription's bit needs the group to still be alive.
    airMouseTeardown(ctx.get());
    task_event_group_release_bit(&event_group, ctx->requestBit);
    task_event_group_destruct(&event_group);

    return 0;
}

}
