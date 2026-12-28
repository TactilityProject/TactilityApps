// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherAssets.h"
#include "WeatherContext.h"
#include "WeatherStorage.h"
#include "WeatherNowForecast.h"
#include "WeatherSettingsView.h"
#include "WeatherUi.h"

/** Shows the toolbar's spinner while a fetch runs, so the other tabs give feedback too */
void setBusy(Context* context, bool busy) {
    if (context->toolbarSpinner != nullptr) {
        if (busy) {
            lv_obj_set_hidden(context->toolbarSpinner, false);
        } else {
            lv_obj_set_hidden(context->toolbarSpinner, true);
        }
    }
    if (context->refreshButton != nullptr) {
        if (busy) {
            lv_obj_add_state(context->refreshButton, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(context->refreshButton, LV_STATE_DISABLED);
        }
    }
}

void setBusyAsync(void* argument) {
    setBusy(static_cast<Context*>(argument), true);
}

void setIdleAsync(void* argument) {
    setBusy(static_cast<Context*>(argument), false);
}

int32_t fetchThread(void* argument) {
    auto* context = static_cast<Context*>(argument);
    WeatherClient client;
    WeatherData data;
    std::string error;
    if (client.fetch(context->requestLatitude, context->requestLongitude, data, error)) {
        context->pendingData = std::move(data);
        context->pendingError.clear();
        context->pendingOk = true;
    } else {
        context->pendingError = std::move(error);
        context->pendingOk = false;
    }
    // fetching is cleared by the handler after it consumes this result, so no new
    // request can replace pendingData before it has been read.
    task_event_group_signal(&context->events, context->fetchBit);
    return 0;
}

int32_t searchThread(void* argument) {
    auto* context = static_cast<Context*>(argument);
    WeatherClient client;
    GeoLocation location;
    std::string error;
    if (client.geocode(context->searchQuery.c_str(), location, error)) {
        context->searchOutcome.name = std::move(location.name);
        context->searchOutcome.latitude = location.latitude;
        context->searchOutcome.longitude = location.longitude;
        context->searchOutcome.found = true;
        context->searchOutcome.error.clear();
    } else {
        context->searchOutcome.found = false;
        context->searchOutcome.error = std::move(error);
    }
    // searching stays set until applySearchAsync() has read this complete result.
    task_event_group_signal(&context->events, context->searchResultBit);
    return 0;
}

void startThread(Context* context, Thread*& thread, const char* name, int32_t (*main)(void*)) {
    if (thread != nullptr) {
        thread_join(thread, portMAX_DELAY, pdMS_TO_TICKS(20));
        thread_free(thread);
        thread = nullptr;
    }
    thread = thread_alloc_full(name, WORKER_STACK_SIZE, main, context, tskNO_AFFINITY);
    if (thread == nullptr || thread_start(thread) != ERROR_NONE) {
        if (thread != nullptr) {
            thread_free(thread);
            thread = nullptr;
        }
    }
}

/** What keeps the forecast from loading, or nullptr when the network is usable */
const char* wifiProblem(Context* context) {
    if (context->wifiDevice == nullptr) {
        return nullptr;
    }
    WifiRadioState radio = WIFI_RADIO_STATE_OFF;
    if (wifi_get_radio_state(context->wifiDevice, &radio) != ERROR_NONE || radio != WIFI_RADIO_STATE_ON) {
        return tr("Wi-Fi is off. Enable it in Settings.");
    }
    WifiStationState station = WIFI_STATION_STATE_DISCONNECTED;
    if (wifi_get_station_state(context->wifiDevice, &station) != ERROR_NONE ||
        station != WIFI_STATION_STATE_CONNECTED) {
        return tr("Wi-Fi is not connected.");
    }
    return nullptr;
}

void onWifiDialogResult(int32_t buttonIndex, void* userData) {
    auto* context = static_cast<Context*>(userData);
    context->wifiDialogShown = false;
    // Retry always re-checks; OK also refreshes when Wi-Fi was enabled meanwhile.
    if (buttonIndex == 0 || (buttonIndex == 1 && wifiProblem(context) == nullptr)) {
        task_event_group_signal(&context->events, context->refreshBit);
    }
}

/** Explains why the forecast can't load without putting the text in the update line */
void showWifiDialog(Context* context) {
    if (context->wifiDialogShown) {
        return;
    }
    const char* issue = wifiProblem(context);
    if (issue == nullptr) {
        return;
    }
    const char* const buttons[] = { tr("Retry"), tr("OK") };
    if (window_manager_alert_dialog(
            context->appInstanceId,
            tr("Wi-Fi"),
            issue,
            buttons,
            2,
            onWifiDialogResult,
            context
        ) == ERROR_NONE) {
        context->wifiDialogShown = true;
    }
}

bool startFetch(Context* context) {
    const char* issue = wifiProblem(context);
    if (issue != nullptr) {
        lvgl_lock();
        context->wifiReady = false;
        context->error.clear();
        lvgl_unlock();
        queueUi(applyDataAsync, context);
        showWifiDialog(context);
        return false;
    }
    lvgl_lock();
    context->wifiReady = true;
    context->error.clear();
    lvgl_unlock();
    if (context->fetching.exchange(true)) {
        context->refreshPending = true;
        return false;
    }
    context->refreshPending = false;
    lvgl_lock();
    context->requestLatitude = context->latitude;
    context->requestLongitude = context->longitude;
    lvgl_unlock();
    startThread(context, context->thread, "weather_fetch", fetchThread);
    if (context->thread == nullptr) {
        // Keep fetching set until the handler consumes this failure, so another
        // request cannot overwrite the pending slot first.
        context->pendingOk = false;
        context->pendingError = tr("Could not start the request");
        task_event_group_signal(&context->events, context->fetchBit);
        return false;
    }
    return true;
}

void startSearch(Context* context) {
    if (context->searching.exchange(true)) {
        return;
    }
    startThread(context, context->searchThread, "weather_search", searchThread);
    if (context->searchThread == nullptr) {
        // Keep searching set until applySearchAsync() has consumed this failure.
        context->searchOutcome.found = false;
        context->searchOutcome.error = tr("Could not start the search");
        task_event_group_signal(&context->events, context->searchResultBit);
    }
}

extern "C" int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    AppL10nScope l10n(APP_ID);

    auto* forecasts = tt::newObject<Forecasts>();
    if (forecasts == nullptr) {
        return 0;
    }
    Context context(*forecasts);
    context.appInstanceId = app_scheduler_current_app_id();

    LvglThemeSettings settings {};
    lvgl_theme_get_settings(&settings);
    context.primary = settings.color_primary;
    context.secondary = settings.color_secondary;
    context.errorColor = settings.color_error;
    context.textColor = lv_color_white();
    context.assetPrefix = "";
    if (lvgl_theme_is_mono()) {
        context.assetPrefix = settings.is_dark ? "mono-white/" : "mono/";
    } else if (!settings.is_dark) {
        context.assetPrefix = "light/";
    }

    loadSettings(&context);
    loadSavedLocations(&context);
    loadCache(&context);

    task_event_group_construct(&context.events);
    check(task_event_group_claim_bit(&context.events, &context.fetchBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&context.events, &context.refreshBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&context.events, &context.settingsBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&context.events, &context.searchRequestBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&context.events, &context.searchResultBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&context.events, &context.selectLocationBit) == ERROR_NONE);
    check(task_event_group_claim_bit(&context.events, &context.wakeBit) == ERROR_NONE);

    Device* wifiDevice = nullptr;
    if (device_get_first_by_type(&WIFI_TYPE, &wifiDevice) == ERROR_NONE) {
        // Keep the device for the radio/station checks even if the event
        // subscription fails; the checks still keep us from fetching while off.
        context.wifiDevice = wifiDevice;
        if (event_subscribe_queue(wifi_event_channel(), wifiDevice, &context.events, WIFI_EVENT_QUEUE_CAPACITY, &context.wifiEventSub) == ERROR_NONE) {
            context.wifiBit = event_subscription_get_bit(context.wifiEventSub);
        }
    }
    context.wifiReady = wifiProblem(&context) == nullptr;

    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &context.events) == ERROR_NONE);

    preloadAssets(&context);

    WindowId window = 0;
    // Without a window the app has no way to close, so it ends
    bool closed = window_manager_open(context.appInstanceId, &context.events, &window, nullptr) != ERROR_NONE;

    if (context.wifiReady) {
        task_event_group_signal(&context.events, context.refreshBit);
    } else {
        showWifiDialog(&context);
    }

    while (!closed) {
        uint32_t flags = 0;
        task_event_group_wait_any(&context.events, &flags, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            if (content.is_new) {
                createWidgets(content.root, &context);
                lv_obj_add_event_cb(content.root, destroyWidgets, LV_EVENT_DELETE, &context);
            }
            window_manager_end(window);
        }

        if ((flags & context.fetchBit) != 0) {
            bool cacheAccepted = false;
            lvgl_lock();
            const bool currentLocation = sameLocation(
                context.requestLatitude,
                context.requestLongitude,
                context.latitude,
                context.longitude
            );
            if (context.pendingOk && currentLocation) {
                context.data = context.pendingData;
                context.hasData = true;
                context.error.clear();
                cacheAccepted = true;
            } else if (currentLocation) {
                context.error = context.pendingError;
            }
            lvgl_unlock();
            // fetching stays set until the cache write finishes, so pendingData
            // cannot be replaced before it is persisted.
            if (cacheAccepted) {
                saveCache(context.pendingData);
            }
            // A result for another location is discarded, not shown as an error.
            context.pendingOk = false;
            context.fetching.store(false, std::memory_order_release);
            queueUi(setIdleAsync, &context);
            queueUi(applyDataAsync, &context);
            if (context.refreshPending) {
                context.refreshPending = false;
                if (startFetch(&context)) {
                    queueUi(setBusyAsync, &context);
                }
            }
        }

        if ((flags & context.refreshBit) != 0) {
            if (startFetch(&context)) {
                queueUi(setBusyAsync, &context);
            }
        }

        if ((flags & context.settingsBit) != 0) {
            const bool settingsSaved = saveSettings(&context);
            const bool locationsSaved = saveSavedLocations(&context);
            if (!settingsSaved || !locationsSaved) {
                context.settingsDirty.store(true);
            }
        }

        if ((flags & context.searchRequestBit) != 0) {
            startSearch(&context);
        }

        if ((flags & context.searchResultBit) != 0) {
            queueUi(applySearchAsync, &context);
        }

        if ((flags & context.selectLocationBit) != 0) {
            bool selected = false;
            lvgl_lock();
            if (context.pendingLocationIndex >= 0 && context.pendingLocationIndex < context.savedCount) {
                context.selectedLocation = context.pendingLocationIndex;
                setLocationFromSaved(&context);
                context.hasData = false;
                context.error.clear();
                context.settingsDirty.store(true);
                selected = true;
            }
            context.pendingLocationIndex = -1;
            lvgl_unlock();
            if (selected) {
                task_event_group_signal(&context.events, context.settingsBit);
                task_event_group_signal(&context.events, context.refreshBit);
                queueUi(applyDataAsync, &context);
            }
        }

        if (context.wifiBit != 0 && (flags & context.wifiBit) != 0) {
            WifiEvent wifiEvent {};
            while (event_poll(context.wifiEventSub, nullptr, &wifiEvent, sizeof(wifiEvent), nullptr) == ERROR_NONE) {
                const char* issue = wifiProblem(&context);
                const bool ready = issue == nullptr;
                if (ready && !context.wifiReady) {
                    context.wifiReady = true;
                    lvgl_lock();
                    context.error.clear();
                    lvgl_unlock();
                    if (context.fetching.load()) {
                        context.refreshPending = true;
                    } else {
                        queueUi(applyDataAsync, &context);
                        task_event_group_signal(&context.events, context.refreshBit);
                    }
                } else if (!ready) {
                    context.wifiReady = false;
                }
            }
        }

        if (context.locationBit != 0 && (flags & context.locationBit) != 0) {
            Location location {};
            if (location_subscription_get(&context.locationSubscription, &location) == ERROR_NONE) {
                const bool valid = std::isfinite(location.latitude) && std::isfinite(location.longitude) &&
                    location.latitude >= -90.0 && location.latitude <= 90.0 &&
                    location.longitude >= -180.0 && location.longitude <= 180.0;
                if (valid) {
                    bool queueLocation = false;
                    lvgl_lock();
                    context.locationOutcome.found = true;
                    context.locationOutcome.name = tr("My location");
                    context.locationOutcome.latitude = location.latitude;
                    context.locationOutcome.longitude = location.longitude;
                    context.locationOutcome.error.clear();
                    context.locationReady = true;
                    location_unsubscribe(&context.locationSubscription);
                    context.locationSubscription = {};
                    context.locationBit = 0;
                    context.locationSubscribed = false;
                    queueLocation = !context.searching.load(std::memory_order_acquire);
                    if (queueLocation) {
                        context.locationQueued = true;
                    }
                    lvgl_unlock();
                    if (queueLocation && queueUi(applyLocationAsync, &context) != LV_RESULT_OK) {
                        lvgl_lock();
                        context.locationQueued = false;
                        context.locationPending = false;
                        context.locationReady = false;
                        lvgl_unlock();
                    }
                }
            }
        }

        AppEvent event {};
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                closed = true;
                break;
            }
        }
    }

    window_manager_close(window);
    // Run UI updates that were already queued while the widgets still had a
    // chance to clean up. The callbacks return early once the widgets are gone.
    lvgl_lock();
    lv_timer_handler();
    lvgl_unlock();
    if (context.thread != nullptr) {
        thread_join(context.thread, portMAX_DELAY, pdMS_TO_TICKS(20));
        thread_free(context.thread);
        context.thread = nullptr;
    }
    if (context.searchThread != nullptr) {
        thread_join(context.searchThread, portMAX_DELAY, pdMS_TO_TICKS(20));
        thread_free(context.searchThread);
        context.searchThread = nullptr;
    }
    if (context.locationSubscribed) {
        location_unsubscribe(&context.locationSubscription);
        context.locationSubscribed = false;
    }
    if (context.settingsDirty.load()) {
        saveSettings(&context);
        saveSavedLocations(&context);
    }
    if (context.wifiEventSub != nullptr) {
        event_unsubscribe(context.wifiEventSub);
        context.wifiEventSub = nullptr;
    }
    if (context.wifiDevice != nullptr) {
        device_put(context.wifiDevice);
        context.wifiDevice = nullptr;
    }

    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_release_bit(&context.events, context.fetchBit);
    task_event_group_release_bit(&context.events, context.refreshBit);
    task_event_group_release_bit(&context.events, context.settingsBit);
    task_event_group_release_bit(&context.events, context.searchRequestBit);
    task_event_group_release_bit(&context.events, context.searchResultBit);
    task_event_group_release_bit(&context.events, context.selectLocationBit);
    task_event_group_release_bit(&context.events, context.wakeBit);
    task_event_group_destruct(&context.events);
    tt::deleteObject(forecasts);
    return 0;
}
