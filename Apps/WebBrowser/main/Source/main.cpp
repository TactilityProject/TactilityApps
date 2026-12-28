#include "Browser.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>
#include <lvgl/lvgl.h>

#include <tactility/check.h>

#include <memory>

extern "C" {

int main(int argc, char* argv[]) {
    // First, so that it closes after everything that translates
    AppL10nScope l10n("tactility.webbrowser");
    AppInstanceId app_instance_id = app_scheduler_current_app_id();

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);

    auto ctx = std::make_unique<Context>();
    ctx->appInstanceId = app_instance_id;
    ctx->eventGroup = &event_group;
    check(task_event_group_claim_bit(&event_group, &ctx->actionBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&event_group, &ctx->loadBit) == ERROR_NONE);
    browserInit(ctx.get(), argc > 1 ? argv[1] : "");

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    WindowId window = 0;
    // Without a window the app has no way to close, so it ends
    bool should_close = window_manager_open(app_instance_id, &event_group, &window, nullptr) != ERROR_NONE;
    while (!should_close) {
        uint32_t flags = 0;
        task_event_group_wait_any(&event_group, &flags, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            if (content.is_new) {
                browserCreateWidgets(content.root, ctx.get());
                lv_obj_add_event_cb(content.root, browserDestroyWidgets, LV_EVENT_DELETE, ctx.get());
            }
            window_manager_end(window);
        }

        if ((flags & ctx->actionBit) != 0) {
            browserRunActions(ctx.get());
        }
        if ((flags & ctx->loadBit) != 0) {
            browserOnLoad(ctx.get());
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                should_close = true;
            }
            if (should_close) break;
        }
    }

    window_manager_close(window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);

    // Waits for the fetch task, which uses the event group
    const uint32_t actionBit = ctx->actionBit;
    const uint32_t loadBit = ctx->loadBit;
    ctx.reset();
    task_event_group_release_bit(&event_group, actionBit);
    task_event_group_release_bit(&event_group, loadBit);
    task_event_group_destruct(&event_group);

    return 0;
}

}
