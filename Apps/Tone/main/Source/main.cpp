// SPDX-License-Identifier: GPL-3.0
#include "Tone.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/manager.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>
#include <lvgl/lvgl.h>

#include <tactility/check.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>

extern "C" {

int main(int argc, char* argv[]) {
    AppL10nScope l10n("tactility.tone");
    AppInstanceId appInstanceId = app_scheduler_current_app_id();

    Context ctx {};
    ctx.appInstanceId = appInstanceId;
    ctx.playback.channels = 2;

    ctx.playbackGate = xSemaphoreCreateMutex();
    check(ctx.playbackGate != nullptr);
    ctx.playback.lifecycleMutex = xSemaphoreCreateMutex();
    check(ctx.playback.lifecycleMutex != nullptr);

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);

    ctx.eventGroup = &eventGroup;
    check(task_event_group_claim_bit(&eventGroup, &ctx.actionBit) == ERROR_NONE);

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
                toneCreateWidgets(content.root, &ctx);
                lv_obj_add_event_cb(content.root, toneDestroyWidgets, LV_EVENT_DELETE, &ctx);
            }
            window_manager_end(window);
        }

        if ((flags & ctx.actionBit) != 0) {
            toneRunAction(&ctx);
        }

        AppEvent event {};
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                shouldClose = true;
                break;
            }
        }
    }

    // Block a play callback that may already be dispatching on the LVGL thread from
    // starting a new task on this context after playback stops and the window goes away.
    xSemaphoreTake(ctx.playbackGate, portMAX_DELAY);
    ctx.closing = true;
    xSemaphoreGive(ctx.playbackGate);

    // Stop playback and join the audio task before the window (and its widgets) are destroyed.
    tone_playback_stop(&ctx.playback);

    window_manager_close(window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_release_bit(&eventGroup, ctx.actionBit);
    task_event_group_destruct(&eventGroup);
    vSemaphoreDelete(ctx.playbackGate);
    vSemaphoreDelete(ctx.playback.lifecycleMutex);

    return 0;
}

} // extern "C"