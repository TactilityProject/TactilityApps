// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherData.h"

#include <AppLocalisation.h>

const char* weatherIconName(int code, bool isDay) {
    if (code == 0 || code == 1) {
        return isDay ? "sun" : "moon";
    }
    if (code == 2) {
        return isDay ? "partly_cloudy" : "partly_cloudy_night";
    }
    if (code == 3) {
        return "cloud";
    }
    if (code == 45 || code == 48) {
        return "fog";
    }
    if (code >= 51 && code <= 57) {
        return "drizzle";
    }
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) {
        return "rain";
    }
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        return "snow";
    }
    if (code >= 95 && code <= 99) {
        return "thunder";
    }
    return "cloud";
}

const char* weatherConditionText(int code) {
    switch (code) {
        case 0: return tr("Clear sky");
        case 1: return tr("Mainly clear");
        case 2: return tr("Partly cloudy");
        case 3: return tr("Overcast");
        case 45: return tr("Fog");
        case 48: return tr("Rime fog");
        case 51: return tr("Light drizzle");
        case 53: return tr("Drizzle");
        case 55: return tr("Heavy drizzle");
        case 56:
        case 57: return tr("Freezing drizzle");
        case 61: return tr("Light rain");
        case 63: return tr("Rain");
        case 65: return tr("Heavy rain");
        case 66:
        case 67: return tr("Freezing rain");
        case 71: return tr("Light snow");
        case 73: return tr("Snow");
        case 75: return tr("Heavy snow");
        case 77: return tr("Snow grains");
        case 80:
        case 81: return tr("Rain showers");
        case 82: return tr("Heavy showers");
        case 85:
        case 86: return tr("Snow showers");
        case 95:
        case 97: return tr("Thunderstorm");
        case 96:
        case 99: return tr("Thunder and hail");
        default: return tr("Unknown");
    }
}
