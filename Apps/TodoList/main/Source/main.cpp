#include "TodoList.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/manager.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>
#include <lvgl/lvgl.h>

#include <tactility/check.h>

#include <memory>

extern "C" {

int main(int argc, char* argv[]) {
    AppL10nScope l10n("tactility.todolist");
    AppInstanceId app_instance_id = app_scheduler_current_app_id();

    auto ctx = std::make_unique<Context>();
    ctx->appInstanceId = app_instance_id;

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);

    ctx->eventGroup = &event_group;
    check(task_event_group_claim_bit(&event_group, &ctx->actionBit) == ERROR_NONE);
    todoListInit(ctx.get());

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    WindowId window = window_manager_create_ext(app_instance_id, todoListCreateWidgets, todoListDestroyWidgets, ctx.get());

    bool should_close = false;
    while (!should_close) {
        uint32_t flags = 0;
        task_event_group_wait_any(&event_group, &flags, portMAX_DELAY);

        if ((flags & ctx->actionBit) != 0) {
            todoListRunActions(ctx.get());
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                should_close = true;
            }
            if (should_close) break;
        }
    }

    window_manager_remove(window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_release_bit(&event_group, ctx->actionBit);
    task_event_group_destruct(&event_group);

    return 0;
}

}
