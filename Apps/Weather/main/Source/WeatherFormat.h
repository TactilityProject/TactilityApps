// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Text formatting for temperatures, wind, dates and sky events */
int displayTemperature(Context* context, double celsius);
int roundValueLocal(double value);
void formatTemperature(Context* context, char* out, size_t size, double celsius);
void formatWind(Context* context, double speed, char* out, size_t size);
const char* weekdayName(const char* date, char* out, size_t size);
const char* directionName(int degrees);
const char* uvLevel(double value);
bool parseIsoLocal(const char* text, time_t* out);
void formatDuration(double seconds, char* out, size_t size);
void moonPhase(time_t now, char* name, size_t nameSize, double* illumination);
const char* directionName(int degrees);
const char* uvLevel(double value);
bool parseIsoLocal(const char* text, time_t* out);
void formatDuration(double seconds, char* out, size_t size);
