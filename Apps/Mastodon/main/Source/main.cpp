// SPDX-License-Identifier: GPL-3.0-or-later
#include "App.h"

#include <AppLocalisation.h>
#include <app/event.h>
#include <app/scheduler.h>
#include <lvgl/lvgl.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/device.h>
#include <tactility/drivers/display.h>

#include <memory>

namespace {

/** Whether the display has no useful shades, so that pictures need dithering */
bool isBlackAndWhite() {
    bool result = false;
    device_for_each_of_type(&DISPLAY_TYPE, &result, [](Device* device, void* context) {
        const DisplayColorFormat format = display_get_color_format(device);
        *static_cast<bool*>(context) =
            format == DISPLAY_COLOR_FORMAT_MONOCHROME || format == DISPLAY_COLOR_FORMAT_GRAYSCALE8;
        return false;
    });
    return result;
}

}

extern "C" {

int main(int argc, char* argv[]) {
    AppL10nScope l10n("julieff.mastodon");
    std::unique_ptr<mastodon::App, mastodon::AppDeleter> app(tt::newObject<mastodon::App>());
    if (app == nullptr) return 1;
    app->appInstanceId = app_scheduler_current_app_id();

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);
    app->eventGroup = &eventGroup;

    uint32_t resultBit = 0;
    check(task_event_group_claim_bit(&eventGroup, &app->actionBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&eventGroup, &resultBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&eventGroup, &app->callbackBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&eventGroup, &app->mediaBit) == ERROR_NONE);
    app->worker.init(&eventGroup, resultBit);
    app->media.init(&eventGroup, app->mediaBit, isBlackAndWhite());

    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE);

    // Without a window the app has no way to close, so it ends
    bool shouldClose = window_manager_open(app->appInstanceId, &eventGroup, &app->window, nullptr) != ERROR_NONE;
    mastodon::startApp(app.get());

    while (!shouldClose) {
        uint32_t flags = 0;
        task_event_group_wait_any(&eventGroup, &flags, portMAX_DELAY);
        {
            // Builds the widgets of a window that is shown again
            mastodon::WindowScope scope(app.get());
        }
        if ((flags & resultBit) != 0) mastodon::handleResult(app.get());
        if ((flags & app->callbackBit) != 0) mastodon::handleCallback(app.get());
        if ((flags & app->actionBit) != 0) mastodon::handleActions(app.get());
        if ((flags & app->mediaBit) != 0) mastodon::updateMedia(app.get());

        AppEvent event {};
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                shouldClose = true;
                break;
            }
        }
    }

    // Stops a running request within about 200 ms, without the LVGL lock
    app->worker.cancel();
    app->media.cancel();
    app->callback.stop();
    mastodon::storePosition(app.get());
    // Waits for dialog results, which still push actions
    window_manager_close(app->window);
    mastodon::freePictures(app.get());
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_release_bit(&eventGroup, app->actionBit);
    task_event_group_release_bit(&eventGroup, resultBit);
    task_event_group_release_bit(&eventGroup, app->callbackBit);
    task_event_group_release_bit(&eventGroup, app->mediaBit);
    task_event_group_destruct(&eventGroup);
    return 0;
}

}
