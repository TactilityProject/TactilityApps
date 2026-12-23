// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherUi.h"
#include "WeatherAssets.h"
#include "WeatherDetailsView.h"
#include "WeatherNowForecast.h"
#include "WeatherSettingsView.h"

/** lv_async_call() touches LVGL's timer list, so it needs the lock off the LVGL task */
lv_result_t queueUi(lv_async_cb_t callback, void* argument) {
    lvgl_lock();
    const lv_result_t result = lv_async_call(callback, argument);
    lvgl_unlock();
    return result;
}

void showPage(Context* context, int page) {
    context->page = page;
    if (context->settingsVisible) {
        context->settingsVisible = false;
        lv_obj_set_hidden(context->settingsView, true);
        lv_obj_set_hidden(context->mainView, false);
    }
    lv_obj_set_hidden(context->nowTile, true);
    lv_obj_set_hidden(context->forecastTile, true);
    lv_obj_set_hidden(context->detailsTile, true);
    if (page == 0) {
        lv_obj_set_hidden(context->nowTile, false);
    } else if (page == 1) {
        lv_obj_set_hidden(context->forecastTile, false);
    } else {
        lv_obj_set_hidden(context->detailsTile, false);
    }
    if (context->tabs != nullptr) {
        lvgl_tabs_set_selected(context->tabs, static_cast<uint32_t>(page));
    }
    if (page == 2) {
        // The details tile was hidden while the data arrived; re-apply it now
        // that the layout (and the sun arc's position) exists.
        lv_async_call(applyDetailsAsync, context);
    }
}



void onClose(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    app_event_emit_close(context->appInstanceId);
}

void onRefreshClicked(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    lv_obj_add_state(context->refreshButton, LV_STATE_DISABLED);
    lv_label_set_text(context->updatedLabel, tr("Updating..."));
    lv_obj_set_style_text_color(context->updatedLabel, context->secondary, 0);
    task_event_group_signal(&context->events, context->refreshBit);
}

void onSettingsClicked(lv_event_t* event) {
    toggleSettings(static_cast<Context*>(lv_event_get_user_data(event)));
}

void onTabChanged(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    showPage(context, static_cast<int>(lvgl_tabs_get_selected(context->tabs)));
}

void onAutoRefresh(lv_timer_t* timer) {
    auto* context = static_cast<Context*>(lv_timer_get_user_data(timer));
    lv_obj_add_state(context->refreshButton, LV_STATE_DISABLED);
    lv_label_set_text(context->updatedLabel, tr("Updating..."));
    lv_obj_set_style_text_color(context->updatedLabel, context->secondary, 0);
    task_event_group_signal(&context->events, context->refreshBit);
}


void createToolbar(Context* context, lv_obj_t* parent) {
    lv_obj_t* toolbar = lvgl_toolbar_create(parent, tr("Weather"));
    lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_CLOSE, onClose, context);
    context->toolbarSpinner = lvgl_toolbar_add_spinner_action(toolbar);
    lv_obj_set_hidden(context->toolbarSpinner, true);
    lv_obj_t* locationButton = lvgl_toolbar_add_text_button_action(toolbar, LVGL_ICON_SHARED_LOCATION_ON, onCityClicked, context);
    lv_obj_set_style_text_font(lv_obj_get_child(locationButton, 0), lvgl_get_shared_icon_default_font(), 0);
    context->refreshButton = lvgl_toolbar_add_text_button_action(toolbar, LV_SYMBOL_REFRESH, onRefreshClicked, context);
    context->gearButton = lvgl_toolbar_add_text_button_action(toolbar, LV_SYMBOL_SETTINGS, onSettingsClicked, context);
}

void createTabs(Context* context, lv_obj_t* parent) {
    context->tabs = lvgl_tabs_create(parent);
    lv_obj_set_width(context->tabs, LV_PCT(100));
    lvgl_tabs_add_tab(context->tabs, tr("Now"));
    lvgl_tabs_add_tab(context->tabs, tr("Forecast"));
    lvgl_tabs_add_tab(context->tabs, tr("Details"));
    lvgl_tabs_set_mode(context->tabs, LVGL_TABS_MODE_FIXED);
    lvgl_tabs_set_selected(context->tabs, 0);
    lv_obj_add_event_cb(context->tabs, onTabChanged, LV_EVENT_VALUE_CHANGED, context);
}


lv_obj_t* createRow(lv_obj_t* parent, bool spaceBetween) {
    lv_obj_t* row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        row,
        spaceBetween ? LV_FLEX_ALIGN_SPACE_BETWEEN : LV_FLEX_ALIGN_START,
        LV_FLEX_ALIGN_CENTER,
        LV_FLEX_ALIGN_CENTER
    );
    lv_obj_set_style_pad_all(row, 0, 0);
    return row;
}

lv_obj_t* createLabel(lv_obj_t* parent, const char* text, LvglFontSize font) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(font), 0);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t* createLabel(lv_obj_t* parent, const char* text, LvglFontSize font, lv_color_t color) {
    lv_obj_t* label = createLabel(parent, text, font);
    lv_obj_set_style_text_color(label, color, 0);
    return label;
}

/** A card that keys can focus so the page scrolls to it, and through it */
void makeFocusable(lv_obj_t* object) {
    lv_obj_set_clickable(object, true);
    lv_obj_set_click_focusable(object, true);
}


lv_obj_t* createTextField(lv_obj_t* parent, const char* placeholder, const char* text) {
    lv_obj_t* field = lv_textarea_create(parent);
    lv_textarea_set_one_line(field, true);
    if (placeholder != nullptr) {
        lv_textarea_set_placeholder_text(field, placeholder);
    }
    if (text != nullptr) {
        lv_textarea_set_text(field, text);
    }
    lv_obj_set_flex_grow(field, 1);
    return field;
}

lv_obj_t* createChipGroup(Context* context, lv_obj_t* parent, const char* caption, const char* const* options, int count,
                          lv_obj_t** chips, ChipChoice* choices, lv_event_cb_t callback, const int* values) {
    lv_obj_t* block = lv_obj_create(parent);
    lv_obj_remove_style_all(block);
    lv_obj_set_width(block, LV_PCT(100));
    lv_obj_set_height(block, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(block, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(block, 4, 0);
    createLabel(block, caption, FONT_SIZE_SMALL);

    lv_obj_t* row = lv_obj_create(block);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, layoutGap(context), 0);
    lv_obj_set_style_pad_row(row, 4, 0);

    for (int index = 0; index < count; index++) {
        lv_obj_t* chip = lvgl_chip_create(row);
        lv_obj_t* label = lv_label_create(chip);
        lv_label_set_text(label, tr(options[index]));
        lv_obj_center(label);
        choices[index].context = context;
        choices[index].value = values[index];
        lv_obj_add_event_cb(chip, callback, LV_EVENT_CLICKED, &choices[index]);
        chips[index] = chip;
    }
    lv_obj_set_style_outline_width(row, 0, LV_STATE_FOCUS_KEY);
    lvgl_grid_navigation_add(row);
    return block;
}


void createWidgets(lv_obj_t* parent, void* userData) {
    auto* context = static_cast<Context*>(userData);
    lv_display_t* display = lv_display_get_default();
    context->wide = display != nullptr && lv_display_get_horizontal_resolution(display) >= 600;

    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_row(parent, 0, 0);
    lv_obj_set_scrollable(parent, false);

    context->textColor = lv_obj_get_style_text_color(parent, LV_PART_MAIN);
    if (lvgl_theme_is_mono()) {
        // Monochrome displays can show the accent colors as white
        context->primary = context->textColor;
        context->secondary = context->textColor;
        context->errorColor = context->textColor;
    }
    createToolbar(context, parent);

    lv_obj_t* content = lv_obj_create(parent);
    lv_obj_remove_style_all(content);
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(content, layoutPadding(context), 0);
    lv_obj_set_style_pad_row(content, 0, 0);
    lv_obj_set_scrollable(content, false);

    context->mainView = lv_obj_create(content);
    lv_obj_remove_style_all(context->mainView);
    lv_obj_set_width(context->mainView, LV_PCT(100));
    lv_obj_set_flex_grow(context->mainView, 1);
    lv_obj_set_flex_flow(context->mainView, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->mainView, 0, 0);
    lv_obj_set_style_pad_row(context->mainView, layoutGap(context), 0);

    createTabs(context, context->mainView);
    createNowTile(context, context->mainView);
    createForecastTile(context, context->mainView);
    createDetailsTile(context, context->mainView);
    createSettingsView(context, content);

    context->root = parent;
    context->refreshTimer = lv_timer_create(onAutoRefresh, static_cast<uint32_t>(context->refreshMinutes) * 60 * 1000, context);

    showPage(context, context->page);
    applyData(context);
}

void destroyWidgets(void* userData) {
    auto* context = static_cast<Context*>(userData);
    if (context->refreshTimer != nullptr) {
        lv_timer_delete(context->refreshTimer);
        context->refreshTimer = nullptr;
    }
    context->root = nullptr;
    context->mainView = nullptr;
    context->settingsView = nullptr;
    context->tabs = nullptr;
    context->nowTile = nullptr;
    context->forecastTile = nullptr;
    context->detailsTile = nullptr;
    for (auto*& row : context->detailRows) {
        row = nullptr;
    }
    for (auto*& value : context->detailValues) {
        value = nullptr;
    }
    context->sunCard = nullptr;
    context->sunContainer = nullptr;
    context->sunLine = nullptr;
    context->sunIcon = nullptr;
    context->sunriseLabel = nullptr;
    context->sunsetLabel = nullptr;
    context->daylightLabel = nullptr;
    context->goldenLabel = nullptr;
    context->moonIcon = nullptr;
    context->moonLabel = nullptr;
    context->refreshButton = nullptr;
    context->toolbarSpinner = nullptr;
    context->gearButton = nullptr;
    context->cityLabel = nullptr;
    context->updatedLabel = nullptr;
    context->heroIcon = nullptr;
    context->temperatureRow = nullptr;
    context->conditionLabel = nullptr;
    context->feelsLabel = nullptr;
    context->highLabel = nullptr;
    context->lowLabel = nullptr;
    for (auto*& value : context->metricValues) {
        value = nullptr;
    }
    context->forecastTitle = nullptr;
    context->chartCard = nullptr;
    context->chartTitle = nullptr;
    context->chartRange = nullptr;
    context->chart = nullptr;
    context->chartSeries = nullptr;
    for (auto& row : context->dayRows) {
        row = {};
    }
    context->searchField = nullptr;
    context->searchButton = nullptr;
    context->savedList = nullptr;
    context->nameField = nullptr;
    context->latitudeField = nullptr;
    context->longitudeField = nullptr;
    context->settingsStatus = nullptr;
    context->applyButton = nullptr;
    for (auto*& chip : context->unitChips) {
        chip = nullptr;
    }
    for (auto*& chip : context->refreshChips) {
        chip = nullptr;
    }
}
