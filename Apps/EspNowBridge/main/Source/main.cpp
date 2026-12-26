#include "EspNowBridge.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>

#include <memory>

extern "C" {

int main(int argc, char* argv[]) {
    AppInstanceId app_instance_id = app_scheduler_current_app_id();
    app_l10n_open("tactility.espnowbridge");

    // Heap-allocated: several background tasks (OTA update, transport-wait, the WiFi event
    // callback) hold a raw Context* across the whole app instance lifetime, well past any single
    // stack frame here.
    auto ctx = std::make_unique<Context>();
    ctx->appInstanceId = app_instance_id;

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);

    espNowBridgeInit(ctx.get(), &event_group);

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
                espNowBridgeCreateWidgets(content.root, ctx.get());
                lv_obj_add_event_cb(content.root, espNowBridgeDestroyWidgets, LV_EVENT_DELETE, ctx.get());
            }
            window_manager_end(window);
        }

        if ((flags & ctx->fileBit) != 0 && !ctx->pickedFilePath.empty()) {
            ctx->pendingUpdateFilePath = ctx->pickedFilePath;
            espNowBridgeApplyPendingUpdate(ctx.get());
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            switch (event.type) {
                case APP_EVENT_CLOSE:
                    should_close = true;
                    break;

                default:
                    break;
            }
            if (should_close) break;
        }

        espNowBridgeProcessWifiEvents(ctx.get());
    }

    window_manager_close(window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    // Must unsubscribe from the WiFi event group (inside espNowBridgeTeardown()) before
    // destructing it below - releasing a subscription's bit needs the group to still be alive.
    espNowBridgeTeardown(ctx.get());
    task_event_group_destruct(&event_group);

    app_l10n_close();
    return 0;
}

}
