// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherDetailsView.h"
#include "WeatherAssets.h"
#include "WeatherFormat.h"
#include "WeatherUi.h"

/* Details ---------------------------------------------------------------------------------- */

constexpr int SUN_POINTS = 19;
constexpr int SUN_HEIGHT = 90;
constexpr int SUN_BASE_Y = 75;
constexpr int SUN_RADIUS_Y = 60;
constexpr int SUN_ICON_SIZE = 20;

void updateSunGeometry(Context* context) {
    if (context->sunCard == nullptr || context->sunContainer == nullptr || context->sunLine == nullptr) {
        return;
    }
    lv_obj_update_layout(context->sunCard);
    int width = lv_obj_get_content_width(context->sunCard);
    if (width <= 0) {
        lv_display_t* display = lv_obj_get_display(context->sunCard);
        if (display == nullptr) {
            return;
        }
        width = lv_display_get_horizontal_resolution(display) - 4 * layoutPadding(context);
    }
    if (width <= 0 || width == context->sunWidth) {
        return;
    }
    context->sunWidth = width;
    lv_obj_set_size(context->sunContainer, width, SUN_HEIGHT);
    lv_obj_set_size(context->sunLine, width, SUN_HEIGHT);
    lv_obj_set_pos(context->sunLine, 0, 0);
    for (int index = 0; index < SUN_POINTS; index++) {
        const double fraction = static_cast<double>(index) / (SUN_POINTS - 1);
        context->sunPoints[index].x = fraction * width;
        context->sunPoints[index].y = SUN_BASE_Y - std::sin(3.141592653589793 * fraction) * SUN_RADIUS_Y;
    }
    lv_line_set_points(context->sunLine, context->sunPoints, SUN_POINTS);
}

void addValueRow(Context* context, lv_obj_t* parent, const char* caption, lv_obj_t** rowOut, lv_obj_t** valueOut) {
    lv_obj_t* row = createRow(parent, true);
    lv_obj_set_style_pad_column(row, layoutGap(context), 0);
    lv_obj_t* label = createLabel(row, tr(caption), FONT_SIZE_SMALL);
    lv_obj_set_flex_grow(label, 1);
    *valueOut = createLabel(row, "--", context->wide ? FONT_SIZE_DEFAULT : FONT_SIZE_SMALL, context->primary);
    *rowOut = row;
}

void setRowVisible(lv_obj_t* row, bool visible) {
    if (visible) {
        lv_obj_set_hidden(row, false);
    } else {
        lv_obj_set_hidden(row, true);
    }
}


void createDetailsTile(Context* context, lv_obj_t* parent) {
    const int gap = layoutGap(context);
    const int padding = layoutPadding(context);

    context->detailsTile = lv_obj_create(parent);
    lv_obj_remove_style_all(context->detailsTile);
    lv_obj_set_width(context->detailsTile, LV_PCT(100));
    lv_obj_set_flex_grow(context->detailsTile, 1);
    lv_obj_set_flex_flow(context->detailsTile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->detailsTile, 0, 0);
    lv_obj_set_style_pad_row(context->detailsTile, gap, 0);
    lv_obj_set_scroll_dir(context->detailsTile, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(context->detailsTile, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_elastic(context->detailsTile, false);
    lv_obj_set_scroll_momentum(context->detailsTile, false);
    lv_obj_set_hidden(context->detailsTile, true);

    lv_obj_t* details = lvgl_card_create(context->detailsTile);
    makeFocusable(details);
    lv_obj_set_width(details, LV_PCT(100));
    lv_obj_set_height(details, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(details, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(details, padding, 0);
    lv_obj_set_style_pad_row(details, context->wide ? 8 : 4, 0);
    createLabel(details, tr("Details"), FONT_SIZE_SMALL, context->secondary);

    static const char* const captions[] = {
        tr_noop("UV index"), tr_noop("Wind"), tr_noop("Pressure"), tr_noop("Visibility"),
        tr_noop("Dew point"), tr_noop("Cloud cover"),
    };
    for (int index = 0; index < 6; index++) {
        addValueRow(context, details, captions[index], &context->detailRows[index], &context->detailValues[index]);
    }

    context->sunCard = lvgl_card_create(context->detailsTile);
    makeFocusable(context->sunCard);
    lv_obj_set_width(context->sunCard, LV_PCT(100));
    lv_obj_set_height(context->sunCard, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(context->sunCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->sunCard, padding, 0);
    lv_obj_set_style_pad_row(context->sunCard, 4, 0);
    createLabel(context->sunCard, tr("Sun & moon"), FONT_SIZE_SMALL, context->secondary);

    lv_obj_t* sunRow = createRow(context->sunCard);
    lv_obj_set_flex_align(sunRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    context->sunContainer = lv_obj_create(sunRow);
    lv_obj_remove_style_all(context->sunContainer);
    lv_obj_set_height(context->sunContainer, SUN_HEIGHT);

    context->sunLine = lv_line_create(context->sunContainer);
    lv_obj_set_height(context->sunLine, SUN_HEIGHT);
    lv_obj_set_pos(context->sunLine, 0, 0);
    lv_obj_set_style_line_width(context->sunLine, 2, 0);
    lv_obj_set_style_line_color(context->sunLine, context->primary, 0);

    context->sunIcon = lv_image_create(context->sunContainer);
    const lv_image_dsc_t* sunAsset = loadIcon(context, "sun", SUN_ICON_SIZE);
    if (sunAsset != nullptr) {
        lv_image_set_src(context->sunIcon, sunAsset);
    }
    updateSunGeometry(context);

    lv_obj_t* sunTimes = createRow(context->sunCard, true);
    context->sunriseLabel = createLabel(sunTimes, "", FONT_SIZE_SMALL);
    context->sunsetLabel = createLabel(sunTimes, "", FONT_SIZE_SMALL);
    context->daylightLabel = createLabel(context->sunCard, "", FONT_SIZE_SMALL, context->secondary);
    context->goldenLabel = createLabel(context->sunCard, "", FONT_SIZE_SMALL, context->secondary);
    lv_obj_t* moonRow = createRow(context->sunCard);
    lv_obj_set_style_pad_column(moonRow, gap, 0);
    context->moonIcon = lv_image_create(moonRow);
    const lv_image_dsc_t* moonAsset = loadIcon(context, "moon", 20);
    if (moonAsset != nullptr) {
        lv_image_set_src(context->moonIcon, moonAsset);
    }
    context->moonLabel = createLabel(moonRow, "", FONT_SIZE_SMALL);
    lv_obj_set_flex_grow(context->moonLabel, 1);

    lvgl_grid_navigation_add(context->detailsTile);
}


void applyDetailsAsync(void* argument) {
    applyDetails(static_cast<Context*>(argument));
}

void applyDetails(Context* context) {
    if (context->detailsTile == nullptr) {
        return;
    }

    updateSunGeometry(context);

    if (!context->hasData) {
        for (auto* row : context->detailRows) {
            setRowVisible(row, false);
        }
        lv_obj_set_hidden(context->sunCard, true);
        return;
    }

    const WeatherData& data = context->data;
    char text[128];

    const double uv = data.dayCount > 0 ? data.days[0].uvMax : MISSING;
    if (hasValue(uv)) {
        std::snprintf(text, sizeof(text), "%.0f (%s)", uv, uvLevel(uv));
        lv_label_set_text(context->detailValues[0], text);
        setRowVisible(context->detailRows[0], true);
    } else {
        setRowVisible(context->detailRows[0], false);
    }

    if (hasValue(data.current.wind)) {
        formatWind(context, data.current.wind, text, sizeof(text));
        if (hasValue(data.current.windGusts)) {
            char gusts[32];
            formatWind(context, data.current.windGusts, gusts, sizeof(gusts));
            std::snprintf(text + std::strlen(text), sizeof(text) - std::strlen(text), tr(" %s, gusts %s"),
                directionName(data.current.windDirection), gusts);
        } else {
            std::snprintf(text + std::strlen(text), sizeof(text) - std::strlen(text), " %s",
                directionName(data.current.windDirection));
        }
        lv_label_set_text(context->detailValues[1], text);
        setRowVisible(context->detailRows[1], true);
    } else {
        setRowVisible(context->detailRows[1], false);
    }

    if (hasValue(data.current.pressure)) {
        std::snprintf(text, sizeof(text), "%.0f hPa", data.current.pressure);
        lv_label_set_text(context->detailValues[2], text);
        setRowVisible(context->detailRows[2], true);
    } else {
        setRowVisible(context->detailRows[2], false);
    }

    if (hasValue(data.current.visibility)) {
        std::snprintf(text, sizeof(text), "%.1f km", data.current.visibility / 1000.0);
        lv_label_set_text(context->detailValues[3], text);
        setRowVisible(context->detailRows[3], true);
    } else {
        setRowVisible(context->detailRows[3], false);
    }

    if (hasValue(data.current.dewPoint)) {
        formatTemperature(context, text, sizeof(text), data.current.dewPoint);
        lv_label_set_text(context->detailValues[4], text);
        setRowVisible(context->detailRows[4], true);
    } else {
        setRowVisible(context->detailRows[4], false);
    }

    if (hasValue(data.current.cloudCover)) {
        std::snprintf(text, sizeof(text), "%.0f%%", data.current.cloudCover);
        lv_label_set_text(context->detailValues[5], text);
        setRowVisible(context->detailRows[5], true);
    } else {
        setRowVisible(context->detailRows[5], false);
    }

    // The moon phase does not depend on the sun times, so it is shown even when
    // the forecast has no sunrise/sunset for today.
    const time_t now = time(nullptr);
    char phase[32];
    double illumination = 0.0;
    moonPhase(now, phase, sizeof(phase), &illumination);
    std::snprintf(text, sizeof(text), "%s  %.0f%%", phase, illumination * 100.0);
    lv_label_set_text(context->moonLabel, text);
    lv_obj_set_hidden(context->sunCard, false);

    time_t sunrise = 0;
    time_t sunset = 0;
    const bool hasSun = data.dayCount > 0 &&
        parseIsoLocal(data.days[0].sunrise, data.utcOffsetSeconds, &sunrise) &&
        parseIsoLocal(data.days[0].sunset, data.utcOffsetSeconds, &sunset) &&
        sunset > sunrise;

    // Only the solar parts hide without sun times; the moon row stays.
    lv_obj_set_hidden(context->sunContainer, !hasSun);
    lv_obj_set_hidden(context->sunriseLabel, !hasSun);
    lv_obj_set_hidden(context->sunsetLabel, !hasSun);
    lv_obj_set_hidden(context->daylightLabel, !hasSun);
    lv_obj_set_hidden(context->goldenLabel, !hasSun);

    if (hasSun) {
        double fraction = static_cast<double>(now - sunrise) / static_cast<double>(sunset - sunrise);
        fraction = std::clamp(fraction, 0.0, 1.0);
        const bool daytime = now >= sunrise && now <= sunset;

        const int iconHalf = SUN_ICON_SIZE / 2;
        const int travel = std::max(0, context->sunWidth - SUN_ICON_SIZE);
        const int center = iconHalf + static_cast<int>(fraction * travel);
        const int y = SUN_BASE_Y - static_cast<int>(std::sin(3.141592653589793 * fraction) * SUN_RADIUS_Y);
        lv_obj_set_pos(context->sunIcon, center - iconHalf, y - iconHalf);
        const lv_image_dsc_t* phaseAsset = loadIcon(context, daytime ? "sun" : "moon", SUN_ICON_SIZE);
        if (phaseAsset != nullptr) {
            lv_image_set_src(context->sunIcon, phaseAsset);
        }

        char riseText[16];
        char setText[16];
        formatLocationTime(sunrise, data.utcOffsetSeconds, riseText, sizeof(riseText));
        formatLocationTime(sunset, data.utcOffsetSeconds, setText, sizeof(setText));
        std::snprintf(text, sizeof(text), tr("Sunrise %s"), riseText);
        lv_label_set_text(context->sunriseLabel, text);
        std::snprintf(text, sizeof(text), tr("Sunset %s"), setText);
        lv_label_set_text(context->sunsetLabel, text);

        double daylight = hasValue(data.days[0].daylightSeconds)
            ? data.days[0].daylightSeconds
            : static_cast<double>(sunset - sunrise);
        char duration[32];
        formatDuration(daylight, duration, sizeof(duration));
        std::snprintf(text, sizeof(text), tr("Daylight %s"), duration);
        lv_label_set_text(context->daylightLabel, text);

        // Keep both golden-hour intervals inside the day. On days shorter than
        // two hours they overlap, which is fine: each interval still starts at
        // or after sunrise and ends at or before sunset.
        char goldenStart[16];
        char goldenEnd[16];
        const time_t goldenRiseEnd = std::min(sunrise + 3600, sunset);
        const time_t goldenSetStart = std::max(sunset - 3600, sunrise);
        formatLocationTime(goldenRiseEnd, data.utcOffsetSeconds, goldenStart, sizeof(goldenStart));
        formatLocationTime(goldenSetStart, data.utcOffsetSeconds, goldenEnd, sizeof(goldenEnd));
        std::snprintf(text, sizeof(text), tr("Golden hour %s-%s, %s-%s"), riseText, goldenStart, goldenEnd, setText);
        lv_label_set_text(context->goldenLabel, text);
    }
}

