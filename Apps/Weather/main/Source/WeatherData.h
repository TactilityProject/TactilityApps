// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cmath>
#include <ctime>
#include <limits>
#include <string>

constexpr int WEATHER_DAYS = 7;
constexpr int WEATHER_HOURS = WEATHER_DAYS * 24;

constexpr double MISSING = std::numeric_limits<double>::quiet_NaN();

inline bool hasValue(double value) {
    return !std::isnan(value);
}

struct CurrentWeather {
    /** ISO timestamp of the current conditions, e.g. "2026-12-14T01:00" */
    char time[20] = {};
    double temperature = MISSING;
    double apparent = MISSING;
    double wind = MISSING;
    double windGusts = MISSING;
    double precipitation = MISSING;
    double dewPoint = MISSING;
    double pressure = MISSING;
    double visibility = MISSING;
    double cloudCover = MISSING;
    int humidity = 0;
    int windDirection = -1;
    int code = -1;
    bool isDay = true;
};

struct HourlyWeather {
    /** ISO timestamp, e.g. "2026-12-14T01:00" */
    char time[20] = {};
    double temperature = MISSING;
};

struct DailyWeather {
    /** YYYY-MM-DD, as Open-Meteo returns it */
    char date[11] = {};
    int code = -1;
    double min = MISSING;
    double max = MISSING;
    double uvMax = MISSING;
    char sunrise[20] = {};
    char sunset[20] = {};
    double daylightSeconds = MISSING;
};

struct WeatherData {
    CurrentWeather current;
    DailyWeather days[WEATHER_DAYS];
    int dayCount = 0;
    HourlyWeather hourly[WEATHER_HOURS];
    int hourlyCount = 0;
    double latitude = 0.0;
    double longitude = 0.0;
    int utcOffsetSeconds = 0;
    time_t fetchedAt = 0;
};

struct GeoLocation {
    std::string name;
    double latitude = 0.0;
    double longitude = 0.0;
};

/** The asset name of the weather icon for a WMO code, e.g. "partly_cloudy". */
const char* weatherIconName(int code, bool isDay);

/** A short human-readable condition for a WMO code. */
const char* weatherConditionText(int code);
