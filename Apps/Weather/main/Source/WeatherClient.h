// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherData.h"

#include <string>

/** Open-Meteo: no API key, JSON in, plain structs out. */
class WeatherClient {
public:
    /** Blocking. Returns false and fills @a error on failure. */
    bool fetch(double latitude, double longitude, WeatherData& out, std::string& error);

    /** Blocking. Resolves a place name to a coordinate. */
    bool geocode(const char* query, GeoLocation& out, std::string& error);
};
