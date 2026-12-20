// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherClient.h"

#include <http/client.h>
#include <json/reader.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

struct BodySource {
    HttpClient* client;
    bool failed;
};

int32_t readBody(void* context, char* buffer, size_t size) {
    auto* source = static_cast<BodySource*>(context);
    const int read = http_client_read(source->client, buffer, size);
    if (read < 0) {
        source->failed = true;
        return -1;
    }
    return read;
}

const char* failureText(HttpClientFailure failure) {
    switch (failure) {
        case HTTP_CLIENT_FAILURE_URL: return "Invalid address";
        case HTTP_CLIENT_FAILURE_CONNECT: return "Could not connect";
        case HTTP_CLIENT_FAILURE_CERTIFICATE: return "Certificate not trusted";
        case HTTP_CLIENT_FAILURE_PROTOCOL: return "Invalid response";
        case HTTP_CLIENT_FAILURE_CANCELLED: return "Request cancelled";
        case HTTP_CLIENT_FAILURE_MEMORY: return "Out of memory";
        case HTTP_CLIENT_FAILURE_NOT_OPEN: return "No response";
        default: return "Request failed";
    }
}

bool readInt(JsonReader* reader, int* out) {
    if (json_reader_peek(reader) == JSON_TYPE_NULL) {
        *out = 0;
        return json_reader_read_null(reader);
    }
    int32_t value = 0;
    if (!json_reader_read_int32(reader, &value)) {
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

bool readOptionalInt(JsonReader* reader, int* out) {
    if (json_reader_peek(reader) == JSON_TYPE_NULL) {
        *out = -1;
        return json_reader_read_null(reader);
    }
    int32_t value = 0;
    if (!json_reader_read_int32(reader, &value)) {
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

bool readDouble(JsonReader* reader, double* out) {
    if (json_reader_peek(reader) == JSON_TYPE_NULL) {
        *out = MISSING;
        return json_reader_read_null(reader);
    }
    return json_reader_read_double(reader, out);
}

template <size_t N>
bool readIntArray(JsonReader* reader, int (&values)[N], int& count) {
    if (!json_reader_enter_array(reader)) {
        return false;
    }
    count = 0;
    while (json_reader_next_item(reader)) {
        if (count < static_cast<int>(N)) {
            if (!readOptionalInt(reader, &values[count])) {
                return false;
            }
            count++;
        } else if (!json_reader_skip(reader)) {
            return false;
        }
    }
    return true;
}

template <size_t N>
bool readDoubleArray(JsonReader* reader, double (&values)[N], int& count) {
    if (!json_reader_enter_array(reader)) {
        return false;
    }
    count = 0;
    while (json_reader_next_item(reader)) {
        if (count < static_cast<int>(N)) {
            if (!readDouble(reader, &values[count])) {
                return false;
            }
            count++;
        } else if (!json_reader_skip(reader)) {
            return false;
        }
    }
    return true;
}

template <size_t N>
bool readStringArray(JsonReader* reader, char (&values)[N][20], int& count) {
    if (!json_reader_enter_array(reader)) {
        return false;
    }
    count = 0;
    while (json_reader_next_item(reader)) {
        if (count < static_cast<int>(N)) {
            if (!json_reader_read_string(reader, values[count], sizeof(values[count]))) {
                return false;
            }
            count++;
        } else if (!json_reader_skip(reader)) {
            return false;
        }
    }
    return true;
}

bool parseCurrent(JsonReader* reader, CurrentWeather& current) {
    if (!json_reader_enter_object(reader)) {
        return false;
    }

    const char* key = nullptr;
    size_t keyLength = 0;
    while (json_reader_next_key(reader, &key, &keyLength)) {
        bool ok;
        if (json_key_equals(key, keyLength, "time")) {
            ok = json_reader_read_string(reader, current.time, sizeof(current.time));
        } else if (json_key_equals(key, keyLength, "temperature_2m")) {
            ok = readDouble(reader, &current.temperature);
        } else if (json_key_equals(key, keyLength, "apparent_temperature")) {
            ok = readDouble(reader, &current.apparent);
        } else if (json_key_equals(key, keyLength, "wind_speed_10m")) {
            ok = readDouble(reader, &current.wind);
        } else if (json_key_equals(key, keyLength, "wind_gusts_10m")) {
            ok = readDouble(reader, &current.windGusts);
        } else if (json_key_equals(key, keyLength, "precipitation")) {
            ok = readDouble(reader, &current.precipitation);
        } else if (json_key_equals(key, keyLength, "dew_point_2m")) {
            ok = readDouble(reader, &current.dewPoint);
        } else if (json_key_equals(key, keyLength, "pressure_msl")) {
            ok = readDouble(reader, &current.pressure);
        } else if (json_key_equals(key, keyLength, "visibility")) {
            ok = readDouble(reader, &current.visibility);
        } else if (json_key_equals(key, keyLength, "cloud_cover")) {
            ok = readDouble(reader, &current.cloudCover);
        } else if (json_key_equals(key, keyLength, "relative_humidity_2m")) {
            ok = readInt(reader, &current.humidity);
        } else if (json_key_equals(key, keyLength, "wind_direction_10m")) {
            ok = readOptionalInt(reader, &current.windDirection);
        } else if (json_key_equals(key, keyLength, "weather_code")) {
            ok = readOptionalInt(reader, &current.code);
        } else if (json_key_equals(key, keyLength, "is_day")) {
            int isDay = 1;
            ok = readInt(reader, &isDay);
            current.isDay = isDay != 0;
        } else {
            ok = json_reader_skip(reader);
        }
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool parseHourly(JsonReader* reader, WeatherData& data) {
    static char times[WEATHER_HOURS][20] = {};
    static double temperatures[WEATHER_HOURS] = {};
    int timeCount = 0;
    int temperatureCount = 0;

    if (!json_reader_enter_object(reader)) {
        return false;
    }

    const char* key = nullptr;
    size_t keyLength = 0;
    while (json_reader_next_key(reader, &key, &keyLength)) {
        bool ok;
        if (json_key_equals(key, keyLength, "time")) {
            ok = readStringArray(reader, times, timeCount);
        } else if (json_key_equals(key, keyLength, "temperature_2m")) {
            ok = readDoubleArray(reader, temperatures, temperatureCount);
        } else {
            ok = json_reader_skip(reader);
        }
        if (!ok) {
            return false;
        }
    }

    data.hourlyCount = std::min({timeCount, temperatureCount, WEATHER_HOURS});
    for (int index = 0; index < data.hourlyCount; index++) {
        std::snprintf(data.hourly[index].time, sizeof(data.hourly[index].time), "%s", times[index]);
        data.hourly[index].temperature = temperatures[index];
    }
    return true;
}

bool parseDaily(JsonReader* reader, WeatherData& data) {
    char dates[WEATHER_DAYS][20] = {};
    char sunrises[WEATHER_DAYS][20] = {};
    char sunsets[WEATHER_DAYS][20] = {};
    int codes[WEATHER_DAYS] = {};
    double maximum[WEATHER_DAYS] = {};
    double minimum[WEATHER_DAYS] = {};
    double uv[WEATHER_DAYS] = {};
    double daylight[WEATHER_DAYS] = {};
    int dateCount = 0;
    int sunriseCount = 0;
    int sunsetCount = 0;
    int codeCount = 0;
    int maximumCount = 0;
    int minimumCount = 0;
    int uvCount = 0;
    int daylightCount = 0;

    if (!json_reader_enter_object(reader)) {
        return false;
    }

    const char* key = nullptr;
    size_t keyLength = 0;
    while (json_reader_next_key(reader, &key, &keyLength)) {
        bool ok;
        if (json_key_equals(key, keyLength, "time")) {
            ok = readStringArray(reader, dates, dateCount);
        } else if (json_key_equals(key, keyLength, "sunrise")) {
            ok = readStringArray(reader, sunrises, sunriseCount);
        } else if (json_key_equals(key, keyLength, "sunset")) {
            ok = readStringArray(reader, sunsets, sunsetCount);
        } else if (json_key_equals(key, keyLength, "weather_code")) {
            ok = readIntArray(reader, codes, codeCount);
        } else if (json_key_equals(key, keyLength, "temperature_2m_max")) {
            ok = readDoubleArray(reader, maximum, maximumCount);
        } else if (json_key_equals(key, keyLength, "temperature_2m_min")) {
            ok = readDoubleArray(reader, minimum, minimumCount);
        } else if (json_key_equals(key, keyLength, "uv_index_max")) {
            ok = readDoubleArray(reader, uv, uvCount);
        } else if (json_key_equals(key, keyLength, "daylight_duration")) {
            ok = readDoubleArray(reader, daylight, daylightCount);
        } else {
            ok = json_reader_skip(reader);
        }
        if (!ok) {
            return false;
        }
    }

    data.dayCount = std::min({ dateCount, codeCount, maximumCount, minimumCount, WEATHER_DAYS });
    for (int index = 0; index < data.dayCount; index++) {
        std::snprintf(data.days[index].date, sizeof(data.days[index].date), "%.10s", dates[index]);
        data.days[index].code = codes[index];
        data.days[index].max = maximum[index];
        data.days[index].min = minimum[index];
        data.days[index].uvMax = index < uvCount ? uv[index] : MISSING;
        data.days[index].daylightSeconds = index < daylightCount ? daylight[index] : MISSING;
        if (index < sunriseCount) {
            std::snprintf(data.days[index].sunrise, sizeof(data.days[index].sunrise), "%s", sunrises[index]);
        }
        if (index < sunsetCount) {
            std::snprintf(data.days[index].sunset, sizeof(data.days[index].sunset), "%s", sunsets[index]);
        }
    }
    return data.dayCount > 0;
}

HttpClient* openJson(const std::string& url, std::string& error) {
    HttpClient* client = http_client_alloc();
    if (client == nullptr) {
        error = "Out of memory";
        return nullptr;
    }
    http_client_set_header(client, "User-Agent", "Tactility (Weather)");
    http_client_set_header(client, "Accept", "application/json");
    http_client_set_timeout(client, 15000);
    http_client_set_max_redirects(client, 5);

    if (http_client_open(client, url.c_str()) != ERROR_NONE) {
        error = failureText(http_client_get_failure(client));
        http_client_free(client);
        return nullptr;
    }
    const int status = http_client_get_status_code(client);
    if (status != 200) {
        char message[48];
        std::snprintf(message, sizeof(message), "Server error %d", status);
        error = message;
        http_client_close(client);
        http_client_free(client);
        return nullptr;
    }
    return client;
}

std::string urlEncode(const char* text) {
    std::string out;
    for (const unsigned char* character = reinterpret_cast<const unsigned char*>(text); *character != '\0'; character++) {
        if (std::isalnum(*character) || *character == '-' || *character == '_' || *character == '.' || *character == '~') {
            out.push_back(static_cast<char>(*character));
        } else {
            char encoded[4];
            std::snprintf(encoded, sizeof(encoded), "%%%02X", *character);
            out += encoded;
        }
    }
    return out;
}

} // namespace

bool WeatherClient::fetch(double latitude, double longitude, WeatherData& out, std::string& error) {
    char url[640];
    const int urlLength = std::snprintf(
        url,
        sizeof(url),
        "https://api.open-meteo.com/v1/forecast"
        "?latitude=%.4f&longitude=%.4f"
        "&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day,precipitation,weather_code,"
        "wind_speed_10m,wind_gusts_10m,wind_direction_10m,pressure_msl,visibility,dew_point_2m,cloud_cover"
        "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,daylight_duration,uv_index_max"
        "&hourly=temperature_2m"
        "&timezone=auto&forecast_days=%d",
        latitude,
        longitude,
        WEATHER_DAYS
    );
    if (urlLength < 0 || static_cast<size_t>(urlLength) >= sizeof(url)) {
        error = "Location is out of range";
        return false;
    }

    HttpClient* client = openJson(url, error);
    if (client == nullptr) {
        return false;
    }

    BodySource body { client, false };
    JsonSource source { readBody, &body };
    char buffer[512];
    JsonReader reader;
    json_reader_init(&reader, source, buffer, sizeof(buffer));

    WeatherData result;
    result.latitude = latitude;
    result.longitude = longitude;
    bool hasCurrent = false;
    bool hasDaily = false;
    bool ok = json_reader_enter_object(&reader);
    if (ok) {
        const char* key = nullptr;
        size_t keyLength = 0;
        while (ok && json_reader_next_key(&reader, &key, &keyLength)) {
            if (json_key_equals(key, keyLength, "current")) {
                hasCurrent = true;
                ok = parseCurrent(&reader, result.current);
            } else if (json_key_equals(key, keyLength, "daily")) {
                hasDaily = true;
                ok = parseDaily(&reader, result);
            } else if (json_key_equals(key, keyLength, "hourly")) {
                ok = parseHourly(&reader, result);
            } else if (json_key_equals(key, keyLength, "utc_offset_seconds")) {
                ok = readInt(&reader, &result.utcOffsetSeconds);
            } else {
                ok = json_reader_skip(&reader);
            }
        }
    }
    if (ok) {
        // A forecast without current conditions or a usable day is not worth showing.
        bool usableDay = false;
        for (int index = 0; index < result.dayCount; index++) {
            if (hasValue(result.days[index].max) && hasValue(result.days[index].min)) {
                usableDay = true;
                break;
            }
        }
        ok = hasCurrent && hasDaily && hasValue(result.current.temperature) && usableDay &&
            !body.failed && json_reader_finish(&reader);
    }

    if (!ok) {
        if (body.failed) {
            error = "Could not read the response";
        } else {
            const char* message = json_reader_get_error_message(&reader);
            error = (message != nullptr && message[0] != '\0') ? message : "Invalid forecast";
        }
        http_client_close(client);
        http_client_free(client);
        return false;
    }

    result.fetchedAt = time(nullptr);
    out = std::move(result);
    http_client_close(client);
    http_client_free(client);
    return true;
}

bool WeatherClient::geocode(const char* query, GeoLocation& out, std::string& error) {
    const std::string url =
        "https://geocoding-api.open-meteo.com/v1/search?name=" + urlEncode(query) +
        "&count=1&language=en&format=json";

    HttpClient* client = openJson(url, error);
    if (client == nullptr) {
        return false;
    }

    BodySource body { client, false };
    JsonSource source { readBody, &body };
    char buffer[256];
    JsonReader reader;
    json_reader_init(&reader, source, buffer, sizeof(buffer));

    bool ok = json_reader_enter_object(&reader);
    bool found = false;
    if (ok) {
        const char* key = nullptr;
        size_t keyLength = 0;
        while (ok && !found && json_reader_next_key(&reader, &key, &keyLength)) {
            if (!json_key_equals(key, keyLength, "results")) {
                ok = json_reader_skip(&reader);
                continue;
            }
            if (!json_reader_enter_array(&reader)) {
                ok = false;
                break;
            }
            if (!json_reader_next_item(&reader)) {
                ok = false;
                break;
            }
            if (!json_reader_enter_object(&reader)) {
                ok = false;
                break;
            }

            char name[96] = {};
            char country[64] = {};
            double latitude = 0.0;
            double longitude = 0.0;
            bool hasLatitude = false;
            bool hasLongitude = false;
            const char* field = nullptr;
            size_t fieldLength = 0;
            while (json_reader_next_key(&reader, &field, &fieldLength)) {
                bool parsed;
                if (json_key_equals(field, fieldLength, "name")) {
                    parsed = json_reader_read_string(&reader, name, sizeof(name));
                } else if (json_key_equals(field, fieldLength, "country")) {
                    parsed = json_reader_read_string(&reader, country, sizeof(country));
                } else if (json_key_equals(field, fieldLength, "latitude")) {
                    parsed = readDouble(&reader, &latitude);
                    hasLatitude = parsed;
                } else if (json_key_equals(field, fieldLength, "longitude")) {
                    parsed = readDouble(&reader, &longitude);
                    hasLongitude = parsed;
                } else {
                    parsed = json_reader_skip(&reader);
                }
                if (!parsed) {
                    ok = false;
                    break;
                }
            }

            if (ok && hasLatitude && hasLongitude && name[0] != '\0') {
                out.name = name;
                if (country[0] != '\0') {
                    out.name += ", ";
                    out.name += country;
                }
                out.latitude = latitude;
                out.longitude = longitude;
                found = true;
            }
        }
    }

    http_client_close(client);
    http_client_free(client);

    if (body.failed) {
        error = "Could not read the response";
        return false;
    }
    if (!found) {
        error = "No place found";
        return false;
    }
    return true;
}
