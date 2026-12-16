// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Settings, saved locations and the offline cache */
void loadSettings(Context* context);
void saveSettings(Context* context);
void loadSavedLocations(Context* context);
void saveSavedLocations(Context* context);
bool sameLocation(double latitudeA, double longitudeA, double latitudeB, double longitudeB);
void setLocationFromSaved(Context* context);
int addOrSelectSavedLocation(Context* context, const char* name, double latitude, double longitude);
void saveCache(const WeatherData& weather);
bool loadCache(Context* context);
