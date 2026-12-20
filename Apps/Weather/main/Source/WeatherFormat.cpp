// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherFormat.h"

#include <cstdint>

/* Formatting ------------------------------------------------------------------------------- */

namespace {

/** Days since 1970-01-01 for a proleptic Gregorian date, without using the device timezone. */
int64_t daysFromCivil(int year, unsigned month, unsigned day) {
    year -= month <= 2 ? 1 : 0;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
    const int adjustedMonth = static_cast<int>(month) + (month > 2 ? -3 : 9);
    const unsigned dayOfYear = static_cast<unsigned>((153 * adjustedMonth + 2) / 5 + static_cast<int>(day) - 1);
    const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(dayOfEra) - 719468;
}

} // namespace

int roundValueLocal(double value) {
    if (!hasValue(value)) {
        return 0;
    }
    return static_cast<int>(value >= 0.0 ? value + 0.5 : value - 0.5);
}

const char* weekdayName(const char* date, char* out, size_t size) {
    int year = 0;
    int month = 0;
    int day = 0;
    if (std::sscanf(date, "%d-%d-%d", &year, &month, &day) != 3) {
        std::snprintf(out, size, "%s", date);
        return out;
    }
    struct tm value {};
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_hour = 12;
    value.tm_isdst = 0;
    if (mktime(&value) == static_cast<time_t>(-1)) {
        std::snprintf(out, size, "%s", date);
        return out;
    }
    static const char* const names[] = {
        tr_noop("Sun"), tr_noop("Mon"), tr_noop("Tue"), tr_noop("Wed"),
        tr_noop("Thu"), tr_noop("Fri"), tr_noop("Sat"),
    };
    std::snprintf(out, size, "%s", tr(names[value.tm_wday]));
    return out;
}

void formatWind(Context* context, double speed, char* out, size_t size) {
    if (!hasValue(speed)) {
        std::snprintf(out, size, "--");
        return;
    }
    if (context->fahrenheit) {
        std::snprintf(out, size, "%d mph", roundValueLocal(speed * 0.621371));
    } else {
        std::snprintf(out, size, "%d km/h", roundValueLocal(speed));
    }
}

const char* directionName(int degrees) {
    static const char* const names[] = {
        tr_noop("N"), tr_noop("NE"), tr_noop("E"), tr_noop("SE"),
        tr_noop("S"), tr_noop("SW"), tr_noop("W"), tr_noop("NW"),
    };
    if (degrees < 0) {
        return "";
    }
    const int index = ((degrees + 22) / 45) % 8;
    return tr(names[index]);
}

const char* uvLevel(double value) {
    if (value < 3.0) return tr("Low");
    if (value < 6.0) return tr("Moderate");
    if (value < 8.0) return tr("High");
    if (value < 11.0) return tr("Very high");
    return tr("Extreme");
}

bool parseIsoLocal(const char* text, int utcOffsetSeconds, time_t* out) {
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    if (std::sscanf(text, "%d-%d-%dT%d:%d", &year, &month, &day, &hour, &minute) != 5) {
        return false;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return false;
    }
    const int64_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    const int64_t seconds = days * 86400 + hour * 3600 + minute * 60 - utcOffsetSeconds;
    *out = static_cast<time_t>(seconds);
    return true;
}

void formatLocationTime(time_t epoch, int utcOffsetSeconds, char* out, size_t size) {
    const int64_t local = static_cast<int64_t>(epoch) + utcOffsetSeconds;
    int64_t daySeconds = local % 86400;
    if (daySeconds < 0) {
        daySeconds += 86400;
    }
    const int hour = static_cast<int>(daySeconds / 3600);
    const int minute = static_cast<int>((daySeconds % 3600) / 60);
    std::snprintf(out, size, "%02d:%02d", hour, minute);
}

void formatDuration(double seconds, char* out, size_t size) {
    const int minutes = static_cast<int>(seconds / 60.0 + 0.5);
    std::snprintf(out, size, "%dh %02dm", minutes / 60, minutes % 60);
}

void moonPhase(time_t now, char* name, size_t nameSize, double* illumination) {
    constexpr double SYNODIC_DAYS = 29.530588853;
    constexpr double REFERENCE_NEW_MOON = 947182440.0; // 2000-01-06 18:14 UTC
    double phase = std::fmod((static_cast<double>(now) - REFERENCE_NEW_MOON) / (SYNODIC_DAYS * 86400.0), 1.0);
    if (phase < 0.0) {
        phase += 1.0;
    }
    *illumination = 0.5 * (1.0 - std::cos(2.0 * 3.141592653589793 * phase));
    if (phase < 0.03 || phase >= 0.97) {
        std::snprintf(name, nameSize, tr("New moon"));
    } else if (phase < 0.22) {
        std::snprintf(name, nameSize, tr("Waxing crescent"));
    } else if (phase < 0.28) {
        std::snprintf(name, nameSize, tr("First quarter"));
    } else if (phase < 0.47) {
        std::snprintf(name, nameSize, tr("Waxing gibbous"));
    } else if (phase < 0.53) {
        std::snprintf(name, nameSize, tr("Full moon"));
    } else if (phase < 0.72) {
        std::snprintf(name, nameSize, tr("Waning gibbous"));
    } else if (phase < 0.78) {
        std::snprintf(name, nameSize, tr("Last quarter"));
    } else {
        std::snprintf(name, nameSize, tr("Waning crescent"));
    }
}

