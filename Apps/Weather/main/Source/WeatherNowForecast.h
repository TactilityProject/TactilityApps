// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Now and Forecast pages */
void createNowTile(Context* context, lv_obj_t* parent);
void createForecastTile(Context* context, lv_obj_t* parent);
void applyData(Context* context);
void applyDataAsync(void* argument);
