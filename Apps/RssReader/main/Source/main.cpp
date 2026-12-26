#include "App.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>
#include <lvgl/lvgl.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/log.h>

#include <sys/stat.h>

#include <memory>

namespace {

constexpr auto* TAG = "RssReader";
/** Must match manifest.properties' app.id */
constexpr auto* APP_ID = "tactility.rssreader";

std::string prepareDataDirectory() {
    char path[256];
    if (app_paths_get_user_data_directory(APP_ID, path, sizeof(path)) != ERROR_NONE) {
        LOG_E(TAG, "Failed to get the data directory");
        return "";
    }
    // Creates the parents too. Those that exist fail, which is fine.
    std::string directory = path;
    for (size_t i = 1; i <= directory.size(); i++) {
        if (i == directory.size() || directory[i] == '/') {
            mkdir(directory.substr(0, i).c_str(), 0777);
        }
    }
    return directory;
}

}

extern "C" {

int main(int argc, char* argv[]) {
    // First, so that it closes after everything that translates
    AppL10nScope l10n(APP_ID);
    auto app = std::make_unique<App>();
    app->appInstanceId = app_scheduler_current_app_id();
    app->store.load(prepareDataDirectory());

    struct TaskEventGroup event_group {};
    task_event_group_construct(&event_group);
    app->eventGroup = &event_group;

    uint32_t fetchBit = 0;
    check(task_event_group_claim_bit(&event_group, &app->actionBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&event_group, &fetchBit) == ERROR_NONE);
    app->fetcher.init(&event_group, fetchBit);

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    WindowId window = 0;
    // Without a window the app has no way to close, so it ends
    bool should_close = window_manager_open(app->appInstanceId, &event_group, &window, nullptr) != ERROR_NONE;
    refresh(app.get());

    while (!should_close) {
        uint32_t flags = 0;
        task_event_group_wait_any(&event_group, &flags, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            if (content.is_new) {
                createWidgets(content.root, app.get());
                lv_obj_add_event_cb(content.root, destroyWidgets, LV_EVENT_DELETE, app.get());
            }
            window_manager_end(window);
        }

        if ((flags & fetchBit) != 0) {
            handleFetch(app.get());
        }
        if ((flags & app->actionBit) != 0) {
            handleActions(app.get());
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                should_close = true;
                break;
            }
        }
    }

    app->fetcher.cancel();
    // Waits for dialog results, which still push actions
    window_manager_close(window);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_release_bit(&event_group, app->actionBit);
    task_event_group_release_bit(&event_group, fetchBit);
    task_event_group_destruct(&event_group);

    return 0;
}

}
