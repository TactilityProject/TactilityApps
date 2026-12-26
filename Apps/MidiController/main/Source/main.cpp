#include "MidiController.h"

#include <app/event.h>
#include <app/manager.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>

#include <memory>

extern "C" {

int main(int argc, char* argv[]) {
    AppInstanceId app_instance_id = app_scheduler_current_app_id();

    auto mc = std::make_unique<MidiController>();
    mc->appInstanceId = app_instance_id;

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    // BLE and USB MIDI start on this task: the LVGL task can't do the flash and NVS work that they need
    mc->attachEventGroup(&event_group);
    mc->detectLocalSound();
    // Before detectBleState(), which only picks up a running BLE session when BLE is the saved choice
    mc->loadSettings();
    mc->detectBleState();

    // Without a window the app has no way to close, so it ends
    bool should_close = window_manager_open(app_instance_id, &event_group, &mc->window, nullptr) != ERROR_NONE;
    while (!should_close) {
        task_event_group_wait_any(&event_group, nullptr, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(mc->window, &content)) {
            if (content.is_new) {
                MidiController::createWidgets(content.root, mc.get());
                lv_obj_add_event_cb(content.root, MidiController::destroyWidgets, LV_EVENT_DELETE, mc.get());
            }
            window_manager_end(mc->window);
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                should_close = true;
                break;
            }
        }

        if (!should_close) {
            mc->processEvents();
        }
    }

    window_manager_close(mc->window);
    app_event_unsubscribe(&sub);
    mc->teardown();
    task_event_group_destruct(&event_group);

    return 0;
}

}
