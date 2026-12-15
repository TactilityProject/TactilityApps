// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherAssets.h"

/* Assets ----------------------------------------------------------------------------------- */

const lv_image_dsc_t* loadAssetImage(Context* context, const std::string& relative) {
    for (const auto& image : context->images) {
        if (image->key == relative) {
            return &image->descriptor;
        }
    }

    char path[PATH_SIZE];
    if (app_paths_get_assets_path(APP_ID, relative.c_str(), path, sizeof(path)) != ERROR_NONE) {
        return nullptr;
    }

    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        return nullptr;
    }
    std::fseek(file, 0, SEEK_END);
    const long fileSize = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (fileSize < static_cast<long>(sizeof(lv_image_header_t))) {
        std::fclose(file);
        return nullptr;
    }

    static const MemoryPolicy PREFER_EXTERNAL = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 0 };
    auto image = std::make_unique<AssetImage>();
    image->key = relative;
    image->size = static_cast<size_t>(fileSize);
    image->bytes = static_cast<uint8_t*>(memory_alloc_with_policy(image->size, &PREFER_EXTERNAL));
    if (image->bytes == nullptr) {
        std::fclose(file);
        return nullptr;
    }
    const size_t read = std::fread(image->bytes, 1, image->size, file);
    std::fclose(file);
    if (read != image->size) {
        return nullptr;
    }

    lv_image_header_t header;
    std::memcpy(&header, image->bytes, sizeof(header));
    if (header.magic != LV_IMAGE_HEADER_MAGIC || header.cf != LV_COLOR_FORMAT_RGB565A8) {
        return nullptr;
    }

    image->descriptor.header = header;
    image->descriptor.data_size = static_cast<uint32_t>(image->size - sizeof(header));
    image->descriptor.data = image->bytes + sizeof(header);
    context->images.push_back(std::move(image));
    return &context->images.back()->descriptor;
}

const lv_image_dsc_t* loadIcon(Context* context, const char* name, int size) {
    char relative[64];
    std::snprintf(relative, sizeof(relative), "%sweather/%s-%d.bin", context->assetPrefix.c_str(), name, size);
    return loadAssetImage(context, relative);
}

const lv_image_dsc_t* loadGlyph(Context* context, const char* name, int size) {
    char relative[64];
    std::snprintf(relative, sizeof(relative), "%stemp/%s-%d.bin", context->assetPrefix.c_str(), name, size);
    return loadAssetImage(context, relative);
}

void setWeatherIcon(Context* context, lv_obj_t* image, const char* name, int size) {
    const lv_image_dsc_t* source = loadIcon(context, name, size);
    if (source == nullptr) {
        lv_obj_set_hidden(image, true);
        return;
    }
    lv_obj_set_hidden(image, false);
    lv_image_set_src(image, source);
}

int heroIconSize(const Context* context) {
    return context->wide ? 96 : 64;
}

int forecastIconSize(const Context* context) {
    return context->wide ? 32 : 26;
}

int temperatureSize(const Context* context) {
    return context->wide ? 64 : 40;
}

int chartHeight(const Context* context) {
    return context->wide ? 170 : 84;
}

int chartPoints(const Context* context) {
    return context->wide ? 24 : 12;
}

int layoutPadding(const Context* context) {
    return context->wide ? 14 : 8;
}

int layoutGap(const Context* context) {
    return context->wide ? 10 : 6;
}

void addGlyph(Context* context, lv_obj_t* parent, const char* name, int size) {
    const lv_image_dsc_t* source = loadGlyph(context, name, size);
    if (source == nullptr) {
        return;
    }
    lv_obj_t* image = lv_image_create(parent);
    lv_image_set_src(image, source);
}

int roundValue(double value) {
    return static_cast<int>(value >= 0.0 ? value + 0.5 : value - 0.5);
}

int displayTemperature(Context* context, double celsius) {
    return roundValue(context->fahrenheit ? celsius * 9.0 / 5.0 + 32.0 : celsius);
}

void formatTemperature(Context* context, char* out, size_t size, double celsius) {
    std::snprintf(out, size, "%d\u00b0", displayTemperature(context, celsius));
}

void setTemperatureImages(Context* context, double celsius) {
    lv_obj_clean(context->temperatureRow);
    int value = displayTemperature(context, celsius);
    const bool negative = value < 0;
    if (negative) {
        value = -value;
    }
    if (negative) {
        addGlyph(context, context->temperatureRow, "minus", temperatureSize(context));
    }
    char digits[12];
    std::snprintf(digits, sizeof(digits), "%d", value);
    for (const char* digit = digits; *digit != '\0'; digit++) {
        char name[2] = { *digit, '\0' };
        addGlyph(context, context->temperatureRow, name, temperatureSize(context));
    }
    addGlyph(context, context->temperatureRow, "degree", temperatureSize(context));
}

void preloadAssets(Context* context) {
    static const char* const weather[] = {
        "sun",
        "moon",
        "partly_cloudy",
        "partly_cloudy_night",
        "cloud",
        "fog",
        "drizzle",
        "rain",
        "snow",
        "thunder",
    };
    static const char* const glyphs[] = {
        "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "degree", "minus",
    };

    for (const char* name : weather) {
        loadIcon(context, name, 32);
        loadIcon(context, name, forecastIconSize(context));
        loadIcon(context, name, heroIconSize(context));
    }
    loadIcon(context, "sun", METRIC_ICON_SIZE);
    loadIcon(context, "moon", METRIC_ICON_SIZE);
    for (const char* glyph : glyphs) {
        loadGlyph(context, glyph, temperatureSize(context));
    }
    for (const char* name : { "humidity", "wind", "precipitation" }) {
        loadIcon(context, name, METRIC_ICON_SIZE);
    }
}
