// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Settings, saved locations and the settings result */
void createSettingsView(Context* context, lv_obj_t* parent);
void toggleSettings(Context* context);
void rebuildSavedList(Context* context);
void applySearchAsync(void* argument);
void applyLocationAsync(void* argument);
void onCityClicked(lv_event_t* event);
