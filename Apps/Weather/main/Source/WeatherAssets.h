// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Assets and the layout sizes derived from the display and theme */
const lv_image_dsc_t* loadIcon(Context* context, const char* name, int size);
void setWeatherIcon(Context* context, lv_obj_t* image, const char* name, int size);
void setTemperatureImages(Context* context, double celsius);
void preloadAssets(Context* context);
int heroIconSize(const Context* context);
int forecastIconSize(const Context* context);
int temperatureSize(const Context* context);
int chartHeight(const Context* context);
int chartPoints(const Context* context);
int layoutPadding(const Context* context);
int layoutGap(const Context* context);
