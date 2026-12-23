// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherStorage.h"

/* Settings --------------------------------------------------------------------------------- */

bool parseStoredCoordinate(const char* text, double minimum, double maximum, double& value) {
    char* end = nullptr;
    value = std::strtod(text, &end);
    if (end == text || !std::isfinite(value)) {
        return false;
    }
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    return value >= minimum && value <= maximum;
}

void loadSettings(Context* context) {
    char path[PATH_SIZE];
    if (app_paths_get_user_data_path(APP_ID, "weather.properties", path, sizeof(path)) != ERROR_NONE) {
        return;
    }
    Preferences* preferences = preferences_open(path);
    if (preferences == nullptr) {
        return;
    }
    bool complete = true;
    char unit[8] = {};
    if (preferences_opt_string(preferences, "unit", unit, sizeof(unit)) == ERROR_NONE) {
        context->fahrenheit = std::strcmp(unit, "F") == 0;
    } else {
        complete = false;
    }
    int32_t refresh = 0;
    if (preferences_opt_int32(preferences, "refresh", &refresh)) {
        for (int option : REFRESH_OPTIONS) {
            if (option == refresh) {
                context->refreshMinutes = refresh;
                break;
            }
        }
    } else {
        complete = false;
    }
    char name[96] = {};
    if (preferences_opt_string(preferences, "name", name, sizeof(name)) == ERROR_NONE && name[0] != '\0') {
        context->locationName = name;
    } else {
        complete = false;
    }
    char coordinate[32] = {};
    double value = 0.0;
    if (preferences_opt_string(preferences, "latitude", coordinate, sizeof(coordinate)) == ERROR_NONE &&
        parseStoredCoordinate(coordinate, -90.0, 90.0, value)) {
        context->latitude = value;
    } else {
        complete = false;
    }
    if (preferences_opt_string(preferences, "longitude", coordinate, sizeof(coordinate)) == ERROR_NONE &&
        parseStoredCoordinate(coordinate, -180.0, 180.0, value)) {
        context->longitude = value;
    } else {
        complete = false;
    }
    preferences_close(preferences);

    // A fresh install has an empty file: write the defaults once so the file is
    // never left empty and the user can see/edit every value.
    if (!complete) {
        saveSettings(context);
    }
}

bool saveSettings(Context* context) {
    char path[PATH_SIZE];
    if (app_paths_get_user_data_path(APP_ID, "weather.properties", path, sizeof(path)) != ERROR_NONE) {
        return false;
    }
    Preferences* preferences = preferences_open(path);
    if (preferences == nullptr) {
        return false;
    }
    bool fahrenheit = false;
    int refreshMinutes = 10;
    char name[96] = {};
    double latitude = 0.0;
    double longitude = 0.0;
    lvgl_lock();
    fahrenheit = context->fahrenheit;
    refreshMinutes = context->refreshMinutes;
    std::snprintf(name, sizeof(name), "%s", context->locationName.c_str());
    latitude = context->latitude;
    longitude = context->longitude;
    context->settingsDirty.store(false);
    lvgl_unlock();
    preferences_put_string(preferences, "unit", fahrenheit ? "F" : "C");
    preferences_put_int32(preferences, "refresh", refreshMinutes);
    preferences_put_string(preferences, "name", name);
    char coordinate[32];
    std::snprintf(coordinate, sizeof(coordinate), "%.6f", latitude);
    preferences_put_string(preferences, "latitude", coordinate);
    std::snprintf(coordinate, sizeof(coordinate), "%.6f", longitude);
    preferences_put_string(preferences, "longitude", coordinate);
    preferences_close(preferences);
    return true;
}

/* Saved locations ------------------------------------------------------------------------- */

bool sameLocation(double latitudeA, double longitudeA, double latitudeB, double longitudeB) {
    return std::fabs(latitudeA - latitudeB) < 0.001 && std::fabs(longitudeA - longitudeB) < 0.001;
}

bool saveSavedLocations(Context* context) {
    char path[PATH_SIZE];
    if (app_paths_get_user_data_path(APP_ID, "weather.properties", path, sizeof(path)) != ERROR_NONE) {
        return false;
    }
    Preferences* preferences = preferences_open(path);
    if (preferences == nullptr) {
        return false;
    }

    SavedLocation locations[MAX_SAVED_LOCATIONS];
    int savedCount = 0;
    int selectedLocation = 0;
    lvgl_lock();
    savedCount = context->savedCount;
    selectedLocation = context->selectedLocation;
    for (int index = 0; index < savedCount; index++) {
        locations[index] = context->savedLocations[index];
    }
    lvgl_unlock();

    preferences_put_int32(preferences, "locations.count", savedCount);
    preferences_put_int32(preferences, "locations.selected", selectedLocation);
    char key[48];
    char value[32];
    for (int index = 0; index < savedCount; index++) {
        const SavedLocation& location = locations[index];
        std::snprintf(key, sizeof(key), "location.%d.name", index);
        preferences_put_string(preferences, key, location.name);
        std::snprintf(key, sizeof(key), "location.%d.latitude", index);
        std::snprintf(value, sizeof(value), "%.6f", location.latitude);
        preferences_put_string(preferences, key, value);
        std::snprintf(key, sizeof(key), "location.%d.longitude", index);
        std::snprintf(value, sizeof(value), "%.6f", location.longitude);
        preferences_put_string(preferences, key, value);
    }
    preferences_close(preferences);
    return true;
}

void setLocationFromSaved(Context* context) {
    if (context->savedCount == 0 || context->selectedLocation < 0 ||
        context->selectedLocation >= context->savedCount) {
        return;
    }
    const SavedLocation& location = context->savedLocations[context->selectedLocation];
    context->locationName = location.name;
    context->latitude = location.latitude;
    context->longitude = location.longitude;
}

void loadSavedLocations(Context* context) {
    char path[PATH_SIZE];
    if (app_paths_get_user_data_path(APP_ID, "weather.properties", path, sizeof(path)) != ERROR_NONE) {
        return;
    }
    Preferences* preferences = preferences_open(path);
    if (preferences == nullptr) {
        return;
    }

    int32_t count = 0;
    int32_t selected = 0;
    preferences_opt_int32(preferences, "locations.selected", &selected);
    if (preferences_opt_int32(preferences, "locations.count", &count) && count > 0) {
        count = std::min<int32_t>(count, MAX_SAVED_LOCATIONS);
        int selectedSlot = -1;
        for (int index = 0; index < count; index++) {
            char key[48];
            char name[64] = {};
            char coordinate[32] = {};
            std::snprintf(key, sizeof(key), "location.%d.name", index);
            if (preferences_opt_string(preferences, key, name, sizeof(name)) != ERROR_NONE || name[0] == '\0') {
                continue;
            }
            std::snprintf(key, sizeof(key), "location.%d.latitude", index);
            double latitude = 0.0;
            if (preferences_opt_string(preferences, key, coordinate, sizeof(coordinate)) != ERROR_NONE ||
                !parseStoredCoordinate(coordinate, -90.0, 90.0, latitude)) {
                continue;
            }
            std::snprintf(key, sizeof(key), "location.%d.longitude", index);
            double longitude = 0.0;
            if (preferences_opt_string(preferences, key, coordinate, sizeof(coordinate)) != ERROR_NONE ||
                !parseStoredCoordinate(coordinate, -180.0, 180.0, longitude)) {
                continue;
            }
            const int slot = context->savedCount;
            SavedLocation& location = context->savedLocations[context->savedCount++];
            std::snprintf(location.name, sizeof(location.name), "%s", name);
            location.latitude = latitude;
            location.longitude = longitude;
            if (index == selected) {
                selectedSlot = slot;
            }
        }
        if (selectedSlot >= 0) {
            context->selectedLocation = selectedSlot;
        } else if (context->savedCount > 0) {
            context->selectedLocation = std::clamp<int>(selected, 0, context->savedCount - 1);
        }
    }
    preferences_close(preferences);

    if (context->savedCount == 0) {
        SavedLocation& location = context->savedLocations[0];
        std::snprintf(location.name, sizeof(location.name), "%s", context->locationName.c_str());
        location.latitude = context->latitude;
        location.longitude = context->longitude;
        context->savedCount = 1;
        context->selectedLocation = 0;
        saveSavedLocations(context);
    } else {
        setLocationFromSaved(context);
    }
}

int addOrSelectSavedLocation(Context* context, const char* name, double latitude, double longitude) {
    int index = -1;
    for (int candidate = 0; candidate < context->savedCount; candidate++) {
        if (sameLocation(context->savedLocations[candidate].latitude,
                         context->savedLocations[candidate].longitude, latitude, longitude)) {
            index = candidate;
            break;
        }
    }
    if (index < 0) {
        if (context->savedCount >= MAX_SAVED_LOCATIONS) {
            return -1;
        }
        index = context->savedCount++;
    }
    const bool coordinatesChanged = !sameLocation(context->latitude, context->longitude, latitude, longitude);
    SavedLocation& location = context->savedLocations[index];
    std::snprintf(location.name, sizeof(location.name), "%s", name);
    location.latitude = latitude;
    location.longitude = longitude;
    context->selectedLocation = index;
    context->locationName = name;
    context->latitude = latitude;
    context->longitude = longitude;
    if (coordinatesChanged) {
        context->hasData = false;
        context->error.clear();
    }
    return index;
}

/* Offline cache ---------------------------------------------------------------------------- */

constexpr uint32_t CACHE_MAGIC = 0x57545231; // "WTR1"
constexpr uint16_t CACHE_VERSION = 3;

struct CacheBlob {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    WeatherData weather;
};

bool cachePath(char* path, size_t size) {
    return app_paths_get_user_data_path(APP_ID, "cache.bin", path, size) == ERROR_NONE;
}

void saveCache(const WeatherData& weather) {
    char path[PATH_SIZE];
    if (!cachePath(path, sizeof(path))) {
        return;
    }
    char temporary[PATH_SIZE + 8];
    const int temporaryLength = std::snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if (temporaryLength < 0 || static_cast<size_t>(temporaryLength) >= sizeof(temporary)) {
        return;
    }
    auto* blob = tt::newObject<CacheBlob>();
    if (blob == nullptr) {
        return;
    }
    blob->magic = CACHE_MAGIC;
    blob->version = CACHE_VERSION;
    blob->weather = weather;
    FILE* file = std::fopen(temporary, "wb");
    if (file == nullptr) {
        tt::deleteObject(blob);
        return;
    }
    const bool written = std::fwrite(blob, sizeof(*blob), 1, file) == 1;
    tt::deleteObject(blob);
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed || std::rename(temporary, path) != 0) {
        std::remove(temporary);
    }
}

bool loadCache(Context* context) {
    char path[PATH_SIZE];
    if (!cachePath(path, sizeof(path))) {
        return false;
    }
    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }
    auto* blob = tt::newObject<CacheBlob>();
    if (blob == nullptr) {
        std::fclose(file);
        return false;
    }
    const size_t read = std::fread(blob, sizeof(*blob), 1, file);
    std::fclose(file);
    const bool valid = read == 1 && blob->magic == CACHE_MAGIC && blob->version == CACHE_VERSION &&
        blob->weather.fetchedAt != 0 &&
        sameLocation(blob->weather.latitude, blob->weather.longitude, context->latitude, context->longitude);
    if (valid) {
        context->data = blob->weather;
        context->hasData = true;
    }
    tt::deleteObject(blob);
    return valid;
}

