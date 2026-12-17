// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherNowForecast.h"
#include "WeatherAssets.h"
#include "WeatherDetailsView.h"
#include "WeatherFormat.h"
#include "WeatherUi.h"

void applyData(Context* context) {
    if (context->root == nullptr) {
        return;
    }

    lv_obj_remove_state(context->refreshButton, LV_STATE_DISABLED);

    if (!context->hasData) {
        lv_label_set_text(context->cityLabel, context->locationName.c_str());
        lv_label_set_text(context->conditionLabel, tr("Waiting for data"));
        lv_label_set_text(context->feelsLabel, "");
        lv_label_set_text(context->highLabel, "");
        lv_label_set_text(context->lowLabel, "");
        for (auto* value : context->metricValues) {
            lv_label_set_text(value, "--");
        }
        lv_obj_clean(context->temperatureRow);
        lv_obj_set_hidden(context->heroIcon, true);
        for (int index = 0; index < FORECAST_DAYS; index++) {
            DayRow& row = context->dayRows[index];
            lv_obj_set_hidden(row.card, true);
            lv_label_set_text(row.day, "");
            lv_label_set_text(row.condition, "");
            lv_obj_set_hidden(row.icon, true);
            lv_label_set_text(row.high, "");
            lv_label_set_text(row.low, "");
        }
        lv_obj_set_hidden(context->chartCard, true);
        lv_label_set_text(context->updatedLabel, context->error.empty() ? tr("Updating...") : context->error.c_str());
        lv_obj_set_style_text_color(context->updatedLabel, context->error.empty() ? context->secondary : context->errorColor, 0);
        applyDetails(context);
        return;
    }

    const WeatherData& data = context->data;
    char text[128];

    lv_label_set_text(context->cityLabel, context->locationName.c_str());
    setTemperatureImages(context, data.current.temperature);
    lv_label_set_text(context->conditionLabel, weatherConditionText(data.current.code));
    setWeatherIcon(context, context->heroIcon, weatherIconName(data.current.code, data.current.isDay), heroIconSize(context));

    if (hasValue(data.current.apparent)) {
        std::snprintf(text, sizeof(text), tr("Feels like %d\u00b0"), displayTemperature(context, data.current.apparent));
        lv_label_set_text(context->feelsLabel, text);
    } else {
        lv_label_set_text(context->feelsLabel, "--");
    }

    if (data.dayCount > 0 && hasValue(data.days[0].max)) {
        std::snprintf(text, sizeof(text), tr("High %d\u00b0"), displayTemperature(context, data.days[0].max));
        lv_label_set_text(context->highLabel, text);
    } else {
        lv_label_set_text(context->highLabel, "--");
    }
    if (data.dayCount > 0 && hasValue(data.days[0].min)) {
        std::snprintf(text, sizeof(text), tr("Low %d\u00b0"), displayTemperature(context, data.days[0].min));
        lv_label_set_text(context->lowLabel, text);
    } else {
        lv_label_set_text(context->lowLabel, "--");
    }

    std::snprintf(text, sizeof(text), "%d%%", data.current.humidity);
    lv_label_set_text(context->metricValues[0], text);
    formatWind(context, data.current.wind, text, sizeof(text));
    lv_label_set_text(context->metricValues[1], text);
    if (hasValue(data.current.precipitation)) {
        std::snprintf(text, sizeof(text), "%.1f mm", data.current.precipitation);
        lv_label_set_text(context->metricValues[2], text);
    } else {
        lv_label_set_text(context->metricValues[2], "--");
    }

    struct tm timestamp {};
    localtime_r(&data.fetchedAt, &timestamp);
    strftime(text, sizeof(text), tr("Updated %H:%M"), &timestamp);
    lv_label_set_text(context->updatedLabel, text);
    lv_obj_set_style_text_color(context->updatedLabel, context->secondary, 0);

    for (int index = 0; index < FORECAST_DAYS; index++) {
        DayRow& row = context->dayRows[index];
        if (index >= data.dayCount) {
            lv_obj_set_hidden(row.card, true);
            continue;
        }
        lv_obj_set_hidden(row.card, false);
        char weekday[16];
        if (index == 0) {
            std::snprintf(weekday, sizeof(weekday), tr("Today"));
        } else {
            weekdayName(data.days[index].date, weekday, sizeof(weekday));
        }
        lv_label_set_text(row.day, weekday);
        lv_label_set_text(row.condition, weatherConditionText(data.days[index].code));
        setWeatherIcon(context, row.icon, weatherIconName(data.days[index].code, true), forecastIconSize(context));
        formatTemperature(context, text, sizeof(text), data.days[index].max);
        lv_label_set_text(row.high, text);
        formatTemperature(context, text, sizeof(text), data.days[index].min);
        lv_label_set_text(row.low, text);
    }

    // Chart: the next chartPoints hours, starting at the current hour.
    bool showChart = data.hourlyCount > 0 && data.current.time[0] != '\0';
    if (showChart) {
        int start = -1;
        for (int index = 0; index < data.hourlyCount; index++) {
            if (std::strncmp(data.hourly[index].time, data.current.time, 13) >= 0) {
                start = index;
                break;
            }
        }
        if (start < 0) {
            start = 0;
        }

        int32_t values[48] = {};
        int count = 0;
        int validCount = 0;
        double minimum = 0.0;
        double maximum = 0.0;
        const int end = std::min(data.hourlyCount, start + chartPoints(context));
        for (int index = start; index < end; index++) {
            if (!hasValue(data.hourly[index].temperature)) {
                values[count++] = LV_CHART_POINT_NONE;
                continue;
            }
            const double converted = context->fahrenheit ? data.hourly[index].temperature * 9.0 / 5.0 + 32.0 : data.hourly[index].temperature;
            values[count++] = roundValueLocal(converted);
            if (validCount == 0) {
                minimum = converted;
                maximum = converted;
            } else {
                minimum = std::min(minimum, converted);
                maximum = std::max(maximum, converted);
            }
            validCount++;
        }

        showChart = validCount >= 2;
        if (showChart) {
            int low = static_cast<int>(std::floor(minimum - 2.0));
            int high = static_cast<int>(std::ceil(maximum + 2.0));
            if (high - low < 4) {
                high = low + 4;
            }
            lv_chart_set_point_count(context->chart, static_cast<uint32_t>(count));
            lv_chart_set_axis_range(context->chart, LV_CHART_AXIS_PRIMARY_Y, low, high);
            lv_chart_set_series_values(context->chart, context->chartSeries, values, static_cast<size_t>(count));
            lv_chart_refresh(context->chart);

            std::snprintf(text, sizeof(text), tr("Temperature, next %d hours"), chartPoints(context));
            lv_label_set_text(context->chartTitle, text);
            char lowText[16];
            char highText[16];
            // minimum/maximum are already in the selected unit.
            std::snprintf(lowText, sizeof(lowText), "%d\u00b0", roundValueLocal(minimum));
            std::snprintf(highText, sizeof(highText), "%d\u00b0", roundValueLocal(maximum));
            std::snprintf(text, sizeof(text), tr("Low %s   High %s"), lowText, highText);
            lv_label_set_text(context->chartRange, text);
        }
    }
    if (showChart) {
        lv_obj_set_hidden(context->chartCard, false);
    } else {
        lv_obj_set_hidden(context->chartCard, true);
    }

    applyDetails(context);
}


void applyDataAsync(void* argument) {
    applyData(static_cast<Context*>(argument));
}


void createNowTile(Context* context, lv_obj_t* parent) {
    const int gap = layoutGap(context);
    context->nowTile = lv_obj_create(parent);
    lv_obj_remove_style_all(context->nowTile);
    lv_obj_set_width(context->nowTile, LV_PCT(100));
    lv_obj_set_flex_grow(context->nowTile, 1);
    lv_obj_set_flex_flow(context->nowTile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->nowTile, 0, 0);
    lv_obj_set_style_pad_row(context->nowTile, gap, 0);
    lv_obj_set_scroll_dir(context->nowTile, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(context->nowTile, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_elastic(context->nowTile, false);
    lv_obj_set_scroll_momentum(context->nowTile, false);
    lv_obj_set_scroll_snap_y(context->nowTile, LV_SCROLL_SNAP_START);

    lv_obj_t* hero = lvgl_card_create(context->nowTile);
    lv_obj_set_width(hero, LV_PCT(100));
    lv_obj_set_height(hero, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(hero, context->wide ? 14 : 6, 0);
    lv_obj_set_style_pad_row(hero, context->wide ? 10 : 4, 0);
    lv_obj_set_scrollbar_mode(hero, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t* heroTop = createRow(hero, true);
    lv_obj_set_style_pad_column(heroTop, gap, 0);
    context->cityLabel = createLabel(heroTop, "--", FONT_SIZE_LARGE, context->primary);

    lv_obj_t* updateRow = lv_obj_create(heroTop);
    lv_obj_remove_style_all(updateRow);
    lv_obj_set_height(updateRow, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(updateRow, 1);
    lv_obj_set_flex_flow(updateRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(updateRow, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(updateRow, 6, 0);


    context->updatedLabel = createLabel(updateRow, "", FONT_SIZE_SMALL, context->secondary);
    lv_obj_set_width(context->updatedLabel, LV_SIZE_CONTENT);
    lv_label_set_long_mode(context->updatedLabel, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(context->updatedLabel, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t* heroRow = createRow(hero);
    lv_obj_set_flex_align(heroRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(heroRow, context->wide ? 32 : 10, 0);
    context->heroIcon = lv_image_create(heroRow);

    context->temperatureRow = lv_obj_create(heroRow);
    lv_obj_remove_style_all(context->temperatureRow);
    lv_obj_set_height(context->temperatureRow, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(context->temperatureRow, 1);
    lv_obj_set_flex_flow(context->temperatureRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(context->temperatureRow, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(context->temperatureRow, 0, 0);
    lv_obj_set_style_pad_column(context->temperatureRow, 1, 0);

    lv_obj_t* conditionRow = createRow(hero, true);
    lv_obj_set_style_pad_column(conditionRow, gap, 0);
    context->conditionLabel = createLabel(conditionRow, tr("Waiting for data"), FONT_SIZE_DEFAULT);
    lv_obj_set_flex_grow(context->conditionLabel, 1);
    lv_label_set_long_mode(context->conditionLabel, LV_LABEL_LONG_MODE_WRAP);
    context->feelsLabel = createLabel(conditionRow, "", FONT_SIZE_SMALL, context->secondary);
    lv_label_set_long_mode(context->feelsLabel, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t* detailsRow = createRow(hero, true);
    lv_obj_set_style_pad_column(detailsRow, gap, 0);
    context->highLabel = createLabel(detailsRow, "", FONT_SIZE_SMALL);
    context->lowLabel = createLabel(detailsRow, "", FONT_SIZE_SMALL);

    lv_obj_t* metrics = lvgl_card_create(context->nowTile);
    lv_obj_set_width(metrics, LV_PCT(100));
    lv_obj_set_height(metrics, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(metrics, context->wide ? 10 : 8, 0);
    lv_obj_set_style_pad_row(metrics, context->wide ? 6 : 4, 0);
    lv_obj_set_scrollbar_mode(metrics, LV_SCROLLBAR_MODE_OFF);

    static const char* const captions[] = { tr_noop("Humidity"), tr_noop("Wind"), tr_noop("Precipitation") };
    static const char* const icons[] = { "humidity", "wind", "precipitation" };
    for (int index = 0; index < 3; index++) {
        lv_obj_t* row = lv_obj_create(metrics);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, context->wide ? 10 : 6, 0);

        const lv_image_dsc_t* icon = loadIcon(context, icons[index], METRIC_ICON_SIZE);
        if (icon != nullptr) {
            lv_obj_t* image = lv_image_create(row);
            lv_image_set_src(image, icon);
        }
        lv_obj_t* caption = createLabel(row, tr(captions[index]), FONT_SIZE_SMALL);
        lv_obj_set_flex_grow(caption, 1);
        context->metricValues[index] = createLabel(row, "--", context->wide ? FONT_SIZE_DEFAULT : FONT_SIZE_SMALL, context->primary);
    }

    makeFocusable(hero);
    makeFocusable(metrics);
    lvgl_grid_navigation_add(context->nowTile);
}

void createForecastTile(Context* context, lv_obj_t* parent) {
    const int gap = layoutGap(context);
    context->forecastTile = lv_obj_create(parent);
    lv_obj_remove_style_all(context->forecastTile);
    lv_obj_set_width(context->forecastTile, LV_PCT(100));
    lv_obj_set_flex_grow(context->forecastTile, 1);
    lv_obj_set_flex_flow(context->forecastTile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->forecastTile, 0, 0);
    lv_obj_set_style_pad_row(context->forecastTile, gap, 0);
    lv_obj_set_scroll_dir(context->forecastTile, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(context->forecastTile, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_elastic(context->forecastTile, false);
    lv_obj_set_scroll_momentum(context->forecastTile, false);
    lv_obj_set_scroll_snap_y(context->forecastTile, LV_SCROLL_SNAP_START);

    char title[24];
    std::snprintf(title, sizeof(title), tr("%d-day forecast"), FORECAST_DAYS);
    context->forecastTitle = createLabel(context->forecastTile, title, FONT_SIZE_SMALL, context->secondary);

    context->chartCard = lvgl_card_create(context->forecastTile);
    lv_obj_set_width(context->chartCard, LV_PCT(100));
    lv_obj_set_height(context->chartCard, chartHeight(context));
    lv_obj_set_flex_flow(context->chartCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->chartCard, context->wide ? 14 : 6, 0);
    lv_obj_set_style_pad_row(context->chartCard, 2, 0);
    makeFocusable(context->chartCard);
    lv_obj_set_hidden(context->chartCard, true);

    lv_obj_t* header = createRow(context->chartCard, true);
    context->chartTitle = createLabel(header, tr("Temperature"), FONT_SIZE_SMALL, context->secondary);
    context->chartRange = createLabel(header, "", FONT_SIZE_SMALL, context->primary);

    context->chart = lv_chart_create(context->chartCard);
    lv_obj_set_width(context->chart, LV_PCT(100));
    lv_obj_set_flex_grow(context->chart, 1);
    lv_chart_set_type(context->chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(context->chart, static_cast<uint32_t>(chartPoints(context)));
    lv_chart_set_div_line_count(context->chart, 2, 3);
    lv_chart_set_axis_range(context->chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1);
    lv_obj_set_style_bg_opa(context->chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(context->chart, 0, 0);
    lv_obj_set_scrollbar_mode(context->chart, LV_SCROLLBAR_MODE_OFF);
    const lv_color_t chartColor = (context->assetPrefix == "mono/" || context->assetPrefix == "mono-white/")
        ? context->textColor
        : context->primary;
    context->chartSeries = lv_chart_add_series(context->chart, chartColor, LV_CHART_AXIS_PRIMARY_Y);

    for (int index = 0; index < FORECAST_DAYS; index++) {
        DayRow& row = context->dayRows[index];
        row.card = lvgl_card_create(context->forecastTile);
        lv_obj_set_width(row.card, LV_PCT(100));
        lv_obj_set_height(row.card, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row.card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row.card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(row.card, context->wide ? 10 : 5, 0);
        lv_obj_set_style_pad_column(row.card, gap, 0);
        lv_obj_set_scrollbar_mode(row.card, LV_SCROLLBAR_MODE_OFF);

        row.day = createLabel(row.card, "", FONT_SIZE_SMALL);
        row.icon = lv_image_create(row.card);
        row.condition = createLabel(row.card, "", FONT_SIZE_SMALL);
        lv_obj_set_flex_grow(row.condition, 1);
        lv_obj_set_style_max_width(row.condition, context->wide ? 500 : 140, 0);
        lv_label_set_long_mode(row.condition, LV_LABEL_LONG_MODE_CLIP);

        lv_obj_t* temperatures = lv_obj_create(row.card);
        lv_obj_remove_style_all(temperatures);
        lv_obj_set_size(temperatures, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(temperatures, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(temperatures, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_style_pad_row(temperatures, 0, 0);
        lv_obj_align(temperatures, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_ignore_layout(temperatures, true);
        row.high = createLabel(temperatures, "", FONT_SIZE_SMALL, context->primary);
        row.low = createLabel(temperatures, "", FONT_SIZE_SMALL, context->secondary);
        makeFocusable(row.card);
    }
    lvgl_grid_navigation_add(context->forecastTile);
}

