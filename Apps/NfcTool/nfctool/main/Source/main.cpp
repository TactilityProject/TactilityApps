// SPDX-License-Identifier: GPL-3.0-or-later
#include "NfcTool.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>

extern "C" {

int main(int argc, char* argv[]) {
    app_l10n_open("tactility.nfctool");

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);

    // Too large for the stack
    auto* ctx = new Context();
    ctx->appInstanceId = app_scheduler_current_app_id();
    ctx->eventGroup = &eventGroup;
    check(task_event_group_claim_bit(&eventGroup, &ctx->actionBit) == ERROR_NONE);

    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE);
    const WindowId window = window_manager_create_ext(ctx->appInstanceId, nfcToolCreateWidgets, nfcToolDestroyWidgets, ctx);

    bool shouldClose = false;
    uint32_t pause = WAIT_FOREVER;
    while (!shouldClose) {
        uint32_t flags = 0;
        task_event_group_wait_any(&eventGroup, &flags, pause == WAIT_FOREVER ? portMAX_DELAY : pdMS_TO_TICKS(pause));

        AppEvent event;
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) shouldClose = true;
        }
        if (shouldClose) break;
        if ((flags & ctx->actionBit) != 0) nfcToolRunRequest(ctx);
        pause = nfcToolScan(ctx);
    }

    window_manager_remove(window);
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    nfcToolStop(ctx);
    task_event_group_release_bit(&eventGroup, ctx->actionBit);
    task_event_group_destruct(&eventGroup);
    delete ctx;

    app_l10n_close();
    return 0;
}

}
