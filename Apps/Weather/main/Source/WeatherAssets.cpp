// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherAssets.h"

#include <lvgl/svg.h>

/* Assets ----------------------------------------------------------------------------------- */

void applyThemeToSvg(Context* context, lv_draw_buf_t* buffer) {
    const std::string& prefix = context->assetPrefix;
    const bool light = prefix == "light/";
    const bool mono = prefix == "mono/";
    const bool monoWhite = prefix == "mono-white/";
    if (!light && !mono && !monoWhite) {
        return;
    }
    const uint32_t width = buffer->header.w;
    const uint32_t height = buffer->header.h;
    const uint32_t stride = buffer->header.stride;
    for (uint32_t y = 0; y < height; y++) {
        auto* pixel = reinterpret_cast<lv_color32_t*>(buffer->data + static_cast<size_t>(y) * stride);
        for (uint32_t x = 0; x < width; x++) {
            if (mono) {
                pixel[x].red = 0;
                pixel[x].green = 0;
                pixel[x].blue = 0;
            } else if (monoWhite) {
                pixel[x].red = 255;
                pixel[x].green = 255;
                pixel[x].blue = 255;
            } else {
                pixel[x].red = static_cast<uint8_t>(pixel[x].red / 2);
                pixel[x].green = static_cast<uint8_t>(pixel[x].green / 2);
                pixel[x].blue = static_cast<uint8_t>(pixel[x].blue / 2);
            }
        }
    }
}

bool parseSvgSize(const std::string& svg, double& width, double& height) {
    const size_t widthPos = svg.find("width=\"");
    const size_t heightPos = svg.find("height=\"");
    if (widthPos == std::string::npos || heightPos == std::string::npos) {
        return false;
    }
    char* end = nullptr;
    width = std::strtod(svg.c_str() + widthPos + 7, &end);
    if (end == svg.c_str() + widthPos + 7) {
        return false;
    }
    height = std::strtod(svg.c_str() + heightPos + 8, &end);
    if (end == svg.c_str() + heightPos + 8) {
        return false;
    }
    return width > 0.0 && height > 0.0;
}

bool readSvgFile(const char* relative, std::string& out) {
    char path[PATH_SIZE];
    if (app_paths_get_assets_path(APP_ID, relative, path, sizeof(path)) != ERROR_NONE) {
        return false;
    }
    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }
    std::fseek(file, 0, SEEK_END);
    const long fileSize = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (fileSize <= 0 || fileSize > 64 * 1024) {
        std::fclose(file);
        return false;
    }
    out.resize(static_cast<size_t>(fileSize));
    const size_t read = std::fread(out.data(), 1, out.size(), file);
    std::fclose(file);
    return read == out.size();
}

const lv_image_dsc_t* loadSvgAsset(Context* context, const std::string& key, const char* relative, int size, double baseSize) {
    for (const auto& image : context->images) {
        if (image->key == key) {
            return &image->descriptor;
        }
    }
    if (size <= 0) {
        return nullptr;
    }
    std::string svg;
    if (!readSvgFile(relative, svg)) {
        return nullptr;
    }
    double svgWidth = 0.0;
    double svgHeight = 0.0;
    if (!parseSvgSize(svg, svgWidth, svgHeight)) {
        return nullptr;
    }
    // Weather icons are 96 px square and requested by output pixel size.
    // Temperature glyphs are drawn from 64 px-font-size artwork and requested
    // by font size, so scale their 64 px dimensions and crop the square canvas.
    const double longest = std::max(svgWidth, svgHeight);
    const long sideValue = static_cast<long>(longest * size / baseSize + 0.5);
    const uint32_t side = static_cast<uint32_t>(sideValue > 0 ? sideValue : 1);
    lv_draw_buf_t* buffer = lvgl_svg_rasterize_data(svg.data(), svg.size(), side);
    if (buffer == nullptr) {
        return nullptr;
    }
    if (buffer->header.cf != LV_COLOR_FORMAT_ARGB8888) {
        lv_draw_buf_destroy(buffer);
        return nullptr;
    }
    applyThemeToSvg(context, buffer);

    const long widthValue = static_cast<long>(svgWidth * side / longest + 0.5);
    const uint32_t width = static_cast<uint32_t>(widthValue > 0 ? widthValue : 1);
    const long heightValue = static_cast<long>(svgHeight * side / longest + 0.5);
    const uint32_t height = static_cast<uint32_t>(heightValue > 0 ? heightValue : 1);
    const uint32_t offsetX = (side - width) / 2;
    const uint32_t offsetY = (side - height) / 2;

    auto image = std::make_unique<AssetImage>();
    image->key = key;
    image->buffer = buffer;
    image->descriptor.header = buffer->header;
    image->descriptor.header.w = width;
    image->descriptor.header.h = height;
    image->descriptor.header.flags = 0;
    image->descriptor.data_size = buffer->data_size;
    image->descriptor.data = buffer->data + static_cast<size_t>(offsetY) * buffer->header.stride + offsetX * 4;
    context->images.push_back(std::move(image));
    return &context->images.back()->descriptor;
}

const lv_image_dsc_t* loadIcon(Context* context, const char* name, int size) {
    char relative[48];
    std::snprintf(relative, sizeof(relative), "weather/%s.svg", name);
    const std::string key = context->assetPrefix + relative + "-" + std::to_string(size);
    return loadSvgAsset(context, key, relative, size, 96.0);
}

const lv_image_dsc_t* loadGlyph(Context* context, const char* name, int size) {
    char relative[48];
    std::snprintf(relative, sizeof(relative), "temp/%s.svg", name);
    const std::string key = context->assetPrefix + relative + "-" + std::to_string(size);
    return loadSvgAsset(context, key, relative, size, 64.0);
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
    if (!hasValue(value)) {
        return 0;
    }
    return static_cast<int>(value >= 0.0 ? value + 0.5 : value - 0.5);
}

int displayTemperature(Context* context, double celsius) {
    if (!hasValue(celsius)) {
        return 0;
    }
    return roundValue(context->fahrenheit ? celsius * 9.0 / 5.0 + 32.0 : celsius);
}

void formatTemperature(Context* context, char* out, size_t size, double celsius) {
    if (!hasValue(celsius)) {
        std::snprintf(out, size, "--");
        return;
    }
    std::snprintf(out, size, "%d\u00b0", displayTemperature(context, celsius));
}

void setTemperatureImages(Context* context, double celsius) {
    lv_obj_clean(context->temperatureRow);
    if (!hasValue(celsius)) {
        return;
    }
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
