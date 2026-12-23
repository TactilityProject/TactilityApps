// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "WeatherClient.h"
#include "WeatherData.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>
#include <app/start.h>
#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/icons/shared.h>
#include <lvgl/lvgl.h>
#include <lvgl/theme.h>
#include <lvgl/widgets/card.h>
#include <lvgl/widgets/chip.h>
#include <lvgl/widgets/icon_button.h>
#include <lvgl/widgets/spinner.h>
#include <lvgl/widgets/text_button.h>
#include <lvgl/widgets/tabs.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/dialog.h>
#include <location/location.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/check.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/concurrent/thread.h>
#include <tactility/device.h>
#include <tactility/drivers/wifi.h>
#include <tactility/error.h>
#include <tactility/event.h>
#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>
#include <tactility/memory.h>
#include <tactility/Memory.hpp>
#include <tactility/preferences.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

constexpr const char* APP_ID = "tactility.weather";
constexpr const char* DEFAULT_NAME = "Amsterdam, The Netherlands";
constexpr double DEFAULT_LATITUDE = 52.374000;
constexpr double DEFAULT_LONGITUDE = 4.889700;
constexpr int FORECAST_DAYS = WEATHER_DAYS;
constexpr int METRIC_ICON_SIZE = 20;
// TLS + JSON need more than 18 KB; 24 KB leaves headroom without failing
// allocation on the smaller devices.
constexpr uint32_t WORKER_STACK_SIZE = 24 * 1024;
constexpr size_t PATH_SIZE = 512;
constexpr int REFRESH_OPTIONS[] = { 5, 10, 30 };
constexpr int MAX_SAVED_LOCATIONS = 8;

struct AssetImage {
    std::string key;
    lv_draw_buf_t* buffer = nullptr;
    lv_image_dsc_t descriptor {};

    ~AssetImage() {
        if (buffer != nullptr) {
            lv_draw_buf_destroy(buffer);
        }
    }
};

struct DayRow {
    lv_obj_t* card = nullptr;
    lv_obj_t* day = nullptr;
    lv_obj_t* icon = nullptr;
    lv_obj_t* condition = nullptr;
    lv_obj_t* high = nullptr;
    lv_obj_t* low = nullptr;
};

struct ChipChoice {
    struct Context* context = nullptr;
    int value = 0;
};

struct SavedLocation {
    char name[64] = {};
    double latitude = 0.0;
    double longitude = 0.0;
};

struct LocationChoice {
    struct Context* context = nullptr;
    int index = 0;
};

struct SettingsOutcome {
    bool found = false;
    double latitude = 0.0;
    double longitude = 0.0;
    std::string name;
    std::string error;
};

/** Large, so it's allocated in external RAM instead of on the app's stack */
struct Forecasts {
    WeatherData pending;
    WeatherData shown;
};

/** Stays in internal RAM: atomic exchanges don't work in external RAM on ESP32-S3 */
struct Context {
    WeatherData& pendingData;
    WeatherData& data;

    explicit Context(Forecasts& forecasts) : pendingData(forecasts.pending), data(forecasts.shown) {}

    AppInstanceId appInstanceId = 0;
    TaskEventGroup events {};
    uint32_t fetchBit = 0;
    uint32_t refreshBit = 0;
    uint32_t settingsBit = 0;
    uint32_t searchRequestBit = 0;
    uint32_t searchResultBit = 0;
    uint32_t selectLocationBit = 0;
    uint32_t wakeBit = 0;

    Thread* thread = nullptr;
    Thread* searchThread = nullptr;
    std::atomic<bool> fetching { false };
    std::atomic<bool> searching { false };
    std::atomic<bool> settingsDirty { false };

    std::string pendingError;
    bool pendingOk = false;
    double requestLatitude = 0.0;
    double requestLongitude = 0.0;
    bool refreshPending = false;

    std::string error;
    bool hasData = false;

    std::string searchQuery;
    SettingsOutcome searchOutcome;
    SettingsOutcome locationOutcome;
    bool locationReady = false;
    bool locationQueued = false;
    bool locationPending = false;

    std::string locationName = DEFAULT_NAME;
    double latitude = DEFAULT_LATITUDE;
    double longitude = DEFAULT_LONGITUDE;
    SavedLocation savedLocations[MAX_SAVED_LOCATIONS];
    LocationChoice savedChoices[MAX_SAVED_LOCATIONS];
    const char* dialogItems[MAX_SAVED_LOCATIONS] = {};
    int savedCount = 0;
    int selectedLocation = 0;
    int pendingLocationIndex = -1;
    LocationSubscription locationSubscription {};
    uint32_t locationBit = 0;
    bool locationSubscribed = false;
    struct Device* wifiDevice = nullptr;
    EventSubscription* wifiEventSub = nullptr;
    uint32_t wifiBit = 0;
    std::atomic<bool> wifiReady { false };
    std::atomic<bool> wifiDialogShown { false };
    bool fahrenheit = false;
    int refreshMinutes = 10;

    bool wide = false;
    std::string assetPrefix;
    lv_color_t primary {};
    lv_color_t secondary {};
    lv_color_t errorColor {};
    lv_color_t textColor {};

    lv_timer_t* refreshTimer = nullptr;
    lv_obj_t* root = nullptr;
    lv_obj_t* mainView = nullptr;
    lv_obj_t* settingsView = nullptr;
    lv_obj_t* tabs = nullptr;
    lv_obj_t* nowTile = nullptr;
    lv_obj_t* forecastTile = nullptr;
    lv_obj_t* detailsTile = nullptr;
    lv_obj_t* refreshButton = nullptr;
    lv_obj_t* toolbarSpinner = nullptr;
    lv_obj_t* gearButton = nullptr;

    lv_obj_t* cityLabel = nullptr;
    lv_obj_t* updatedLabel = nullptr;
    lv_obj_t* heroIcon = nullptr;
    lv_obj_t* temperatureRow = nullptr;
    lv_obj_t* conditionLabel = nullptr;
    lv_obj_t* feelsLabel = nullptr;
    lv_obj_t* highLabel = nullptr;
    lv_obj_t* lowLabel = nullptr;
    lv_obj_t* metricValues[3] = {};

    lv_obj_t* forecastTitle = nullptr;
    lv_obj_t* chartCard = nullptr;
    lv_obj_t* chartTitle = nullptr;
    lv_obj_t* chartRange = nullptr;
    lv_obj_t* chart = nullptr;
    lv_chart_series_t* chartSeries = nullptr;
    DayRow dayRows[FORECAST_DAYS];

    lv_obj_t* detailRows[6] = {};
    lv_obj_t* detailValues[6] = {};
    lv_obj_t* sunCard = nullptr;
    lv_obj_t* sunContainer = nullptr;
    lv_obj_t* sunLine = nullptr;
    lv_point_precise_t sunPoints[19] = {};
    int sunWidth = 0;
    lv_obj_t* sunIcon = nullptr;
    lv_obj_t* sunriseLabel = nullptr;
    lv_obj_t* sunsetLabel = nullptr;
    lv_obj_t* daylightLabel = nullptr;
    lv_obj_t* goldenLabel = nullptr;
    lv_obj_t* moonIcon = nullptr;
    lv_obj_t* moonLabel = nullptr;

    lv_obj_t* searchField = nullptr;
    lv_obj_t* searchButton = nullptr;
    lv_obj_t* savedList = nullptr;
    lv_obj_t* nameField = nullptr;
    lv_obj_t* latitudeField = nullptr;
    lv_obj_t* longitudeField = nullptr;
    lv_obj_t* settingsStatus = nullptr;
    lv_obj_t* applyButton = nullptr;
    lv_obj_t* unitChips[2] = {};
    lv_obj_t* refreshChips[3] = {};
    ChipChoice unitChoices[2] = {};
    ChipChoice refreshChoices[3] = {};

    bool settingsVisible = false;
    int page = 0;
    std::vector<std::unique_ptr<AssetImage>> images;
};
