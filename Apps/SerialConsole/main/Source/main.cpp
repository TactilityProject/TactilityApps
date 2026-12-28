#include "SerialConsole.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/manager.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>

#include <memory>

extern "C" {

int main(int argc, char* argv[]) {
    AppL10nScope l10n("tactility.serialconsole");
    AppInstanceId app_instance_id = app_scheduler_current_app_id();

    // Heap-allocated: ConsoleViewState spawns two background threads (uartThread/viewThread)
    // whose lambdas capture this Context's address, and those threads keep running across a
    // window burial/resurface cycle (only the widget tree gets destroyed then, see
    // ConsoleView.h's consoleViewRebuildWidgets()) - so it can't be a stack frame tied to this
    // function's own lifetime in the way a simpler app's Context could be.
    auto ctx = std::make_unique<Context>();
    ctx->appInstanceId = app_instance_id;

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    // Without a window the app has no way to close, so it ends
    bool should_close = window_manager_open(app_instance_id, &event_group, &ctx->window, nullptr) != ERROR_NONE;
    while (!should_close) {
        task_event_group_wait_any(&event_group, nullptr, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(ctx->window, &content)) {
            if (content.is_new) {
                serialConsoleCreateWidgets(content.root, ctx.get());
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
    }

    window_manager_close(ctx->window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_destruct(&event_group);
    serialConsoleTeardown(ctx.get());

    return 0;
}

}
