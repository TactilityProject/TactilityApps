// SPDX-License-Identifier: GPL-3.0-or-later
#include "WeatherSettingsView.h"

#include <cctype>
#include "WeatherAssets.h"
#include "WeatherFormat.h"
#include "WeatherNowForecast.h"
#include "WeatherStorage.h"
#include "WeatherUi.h"

void syncSettingsView(Context* context) {
    if (context->nameField == nullptr) {
        return;
    }
    lv_textarea_set_text(context->nameField, context->locationName.c_str());
    char coordinate[32];
    std::snprintf(coordinate, sizeof(coordinate), "%.4f", context->latitude);
    lv_textarea_set_text(context->latitudeField, coordinate);
    std::snprintf(coordinate, sizeof(coordinate), "%.4f", context->longitude);
    lv_textarea_set_text(context->longitudeField, coordinate);
    lv_textarea_set_text(context->searchField, "");
    for (int index = 0; index < 2; index++) {
        if ((index == 1) == context->fahrenheit) {
            lv_obj_add_state(context->unitChips[index], LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(context->unitChips[index], LV_STATE_CHECKED);
        }
    }
    for (int index = 0; index < 3; index++) {
        if (REFRESH_OPTIONS[index] == context->refreshMinutes) {
            lv_obj_add_state(context->refreshChips[index], LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(context->refreshChips[index], LV_STATE_CHECKED);
        }
    }
    lv_label_set_text(context->settingsStatus, "");
    rebuildSavedList(context);
}


void toggleSettings(Context* context) {
    context->settingsVisible = !context->settingsVisible;
    if (context->settingsVisible) {
        syncSettingsView(context);
        lv_obj_set_hidden(context->mainView, true);
        lv_obj_set_hidden(context->settingsView, false);
    } else {
        lv_obj_set_hidden(context->settingsView, true);
        lv_obj_set_hidden(context->mainView, false);
    }
}

/* Data ------------------------------------------------------------------------------------- */



void applySettingsOutcome(Context* context, const SettingsOutcome& outcome) {
    lv_obj_remove_state(context->searchButton, LV_STATE_DISABLED);
    if (outcome.found) {
        lv_textarea_set_text(context->nameField, outcome.name.c_str());
        char coordinate[32];
        std::snprintf(coordinate, sizeof(coordinate), "%.4f", outcome.latitude);
        lv_textarea_set_text(context->latitudeField, coordinate);
        std::snprintf(coordinate, sizeof(coordinate), "%.4f", outcome.longitude);
        lv_textarea_set_text(context->longitudeField, coordinate);
        std::snprintf(coordinate, sizeof(coordinate), tr("Found %s"), outcome.name.c_str());
        lv_label_set_text(context->settingsStatus, coordinate);
        lv_obj_set_style_text_color(context->settingsStatus, context->primary, 0);
    } else {
        lv_label_set_text(context->settingsStatus, outcome.error.c_str());
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
    }
}

void applySearchAsync(void* argument) {
    auto* context = static_cast<Context*>(argument);
    lvgl_lock();
    const SettingsOutcome outcome = context->searchOutcome;
    if (context->root == nullptr) {
        context->searching.store(false, std::memory_order_release);
        context->locationReady = false;
        context->locationQueued = false;
        context->locationPending = false;
        lvgl_unlock();
        return;
    }
    applySettingsOutcome(context, outcome);
    context->searching.store(false, std::memory_order_release);
    const bool applyLocation = context->locationReady && !context->locationQueued;
    if (applyLocation) {
        context->locationQueued = true;
    }
    lvgl_unlock();
    if (applyLocation && queueUi(applyLocationAsync, context) != LV_RESULT_OK) {
        lvgl_lock();
        context->locationQueued = false;
        context->locationPending = false;
        context->locationReady = false;
        lvgl_unlock();
    }
}

void applyLocationAsync(void* argument) {
    auto* context = static_cast<Context*>(argument);
    lvgl_lock();
    const SettingsOutcome outcome = context->locationOutcome;
    context->locationQueued = false;
    context->locationReady = false;
    context->locationPending = false;
    if (context->root != nullptr) {
        applySettingsOutcome(context, outcome);
    }
    lvgl_unlock();
}

/* Callbacks -------------------------------------------------------------------------------- */


void onSearchClicked(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    if (context->searching.load()) {
        lv_label_set_text(context->settingsStatus, tr("Searching..."));
        lv_obj_set_style_text_color(context->settingsStatus, context->secondary, 0);
        return;
    }
    const char* query = lv_textarea_get_text(context->searchField);
    if (query == nullptr || std::strlen(query) < 2) {
        lv_label_set_text(context->settingsStatus, tr("Type at least two characters"));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    context->searchQuery = query;
    lv_obj_add_state(context->searchButton, LV_STATE_DISABLED);
    lv_label_set_text(context->settingsStatus, tr("Searching..."));
    lv_obj_set_style_text_color(context->settingsStatus, context->textColor, 0);
    task_event_group_signal(&context->events, context->searchRequestBit);
}

/** After a selection in a form the focus goes to the button the user needs next, when keys are the input */
void focusApplyIfKeyNavigation(Context* context) {
    if (context->applyButton == nullptr) {
        return;
    }
    lv_obj_t* row = lv_obj_get_parent(context->applyButton);
    if (row != nullptr) {
        lvgl_grid_navigation_focus_without_touch(row, context->applyButton);
    }
}

void onUnitChip(lv_event_t* event) {
    auto* choice = static_cast<ChipChoice*>(lv_event_get_user_data(event));
    auto* context = choice->context;
    const bool fahrenheit = choice->value == 1;
    if (context->fahrenheit == fahrenheit) {
        return;
    }
    context->fahrenheit = fahrenheit;
    for (int index = 0; index < 2; index++) {
        if (index == choice->value) {
            lv_obj_add_state(context->unitChips[index], LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(context->unitChips[index], LV_STATE_CHECKED);
        }
    }
    context->settingsDirty.store(true);
    task_event_group_signal(&context->events, context->settingsBit);
    if (context->hasData) {
        applyData(context);
    }
    focusApplyIfKeyNavigation(context);
}

void onRefreshChip(lv_event_t* event) {
    auto* choice = static_cast<ChipChoice*>(lv_event_get_user_data(event));
    auto* context = choice->context;
    if (context->refreshMinutes == choice->value) {
        return;
    }
    context->refreshMinutes = choice->value;
    for (int index = 0; index < 3; index++) {
        if (REFRESH_OPTIONS[index] == choice->value) {
            lv_obj_add_state(context->refreshChips[index], LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(context->refreshChips[index], LV_STATE_CHECKED);
        }
    }
    if (context->refreshTimer != nullptr) {
        lv_timer_set_period(context->refreshTimer, static_cast<uint32_t>(context->refreshMinutes) * 60 * 1000);
    }
    context->settingsDirty.store(true);
    task_event_group_signal(&context->events, context->settingsBit);
    focusApplyIfKeyNavigation(context);
}

bool parseCoordinateInput(const char* text, double minimum, double maximum, double& value) {
    char* end = nullptr;
    value = std::strtod(text, &end);
    if (end == text || !std::isfinite(value)) {
        return false;
    }
    while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    return value >= minimum && value <= maximum;
}

void onApplyClicked(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    const char* latitudeText = lv_textarea_get_text(context->latitudeField);
    const char* longitudeText = lv_textarea_get_text(context->longitudeField);
    double latitude = 0.0;
    if (!parseCoordinateInput(latitudeText, -90.0, 90.0, latitude)) {
        lv_label_set_text(context->settingsStatus, tr("Latitude must be between -90 and 90"));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    double longitude = 0.0;
    if (!parseCoordinateInput(longitudeText, -180.0, 180.0, longitude)) {
        lv_label_set_text(context->settingsStatus, tr("Longitude must be between -180 and 180"));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    const char* name = lv_textarea_get_text(context->nameField);
    const int index = addOrSelectSavedLocation(
        context,
        (name != nullptr && name[0] != '\0') ? name : DEFAULT_NAME,
        latitude,
        longitude
    );
    if (index < 0) {
        lv_label_set_text(context->settingsStatus, tr("Saved locations are full. Delete one first."));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    applyData(context);
    context->settingsDirty.store(true);
    task_event_group_signal(&context->events, context->settingsBit);

    if (context->settingsVisible) {
        toggleSettings(context);
    }
    showPage(context, 0);
    task_event_group_signal(&context->events, context->refreshBit);
}

/* Widgets ---------------------------------------------------------------------------------- */

void syncSettingsAsync(void* argument) {
    syncSettingsView(static_cast<Context*>(argument));
}

void onQuickLocationSelected(int32_t index, void* userData) {
    if (index == WINDOW_DIALOG_DISMISSED) {
        return;
    }
    auto* context = static_cast<Context*>(userData);
    context->pendingLocationIndex = index;
    task_event_group_signal(&context->events, context->selectLocationBit);
}

void onCityClicked(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    if (context->savedCount == 0) {
        return;
    }
    for (int index = 0; index < context->savedCount; index++) {
        context->dialogItems[index] = context->savedLocations[index].name;
    }
    window_manager_selection_dialog(
        context->appInstanceId,
        tr("Locations"),
        context->dialogItems,
        static_cast<uint32_t>(context->savedCount),
        onQuickLocationSelected,
        context
    );
}

void onSavedLocationClicked(lv_event_t* event) {
    auto* choice = static_cast<LocationChoice*>(lv_event_get_user_data(event));
    auto* context = choice->context;
    if (choice->index < 0 || choice->index >= context->savedCount) {
        return;
    }
    context->selectedLocation = choice->index;
    setLocationFromSaved(context);
    context->hasData = false;
    context->error.clear();
    applyData(context);
    context->settingsDirty.store(true);
    task_event_group_signal(&context->events, context->settingsBit);
    task_event_group_signal(&context->events, context->refreshBit);
    lv_async_call(syncSettingsAsync, context);
}

void onDeleteLocationClicked(lv_event_t* event) {
    auto* choice = static_cast<LocationChoice*>(lv_event_get_user_data(event));
    auto* context = choice->context;
    if (context->savedCount <= 1) {
        lv_label_set_text(context->settingsStatus, tr("Keep at least one location"));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    const int index = choice->index;
    if (index < 0 || index >= context->savedCount) {
        return;
    }
    const bool removedSelected = index == context->selectedLocation;
    for (int move = index; move < context->savedCount - 1; move++) {
        context->savedLocations[move] = context->savedLocations[move + 1];
    }
    context->savedCount--;
    if (context->selectedLocation >= context->savedCount) {
        context->selectedLocation = context->savedCount - 1;
    } else if (context->selectedLocation > index) {
        context->selectedLocation--;
    }
    if (removedSelected) {
        setLocationFromSaved(context);
        context->hasData = false;
        context->error.clear();
        applyData(context);
        task_event_group_signal(&context->events, context->refreshBit);
    }
    context->settingsDirty.store(true);
    task_event_group_signal(&context->events, context->settingsBit);
    lv_async_call(syncSettingsAsync, context);
}

void onUseLocationClicked(lv_event_t* event) {
    auto* context = static_cast<Context*>(lv_event_get_user_data(event));
    if (!location_is_enabled()) {
        lv_label_set_text(context->settingsStatus, tr("Location services are off. Enable them in Settings."));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    if (context->locationPending || context->locationSubscribed) {
        lv_label_set_text(context->settingsStatus, tr("Waiting for a location fix..."));
        lv_obj_set_style_text_color(context->settingsStatus, context->textColor, 0);
        return;
    }
    context->locationSubscription = {};
    const error_t error = location_subscribe_with_precision(&context->locationSubscription, &context->events, "Weather", LOCATION_PRECISION_APPROXIMATE);
    if (error != ERROR_NONE) {
        lv_label_set_text(context->settingsStatus, tr("Could not start location services"));
        lv_obj_set_style_text_color(context->settingsStatus, context->errorColor, 0);
        return;
    }
    context->locationBit = context->locationSubscription.bit;
    context->locationSubscribed = true;
    context->locationPending = true;
    context->locationReady = false;
    context->locationQueued = false;
    // The service may already have a current fix (or may report one before the
    // bit is stored above). Signal the bit ourselves and wake the app loop,
    // whose wait mask predates this newly claimed bit.
    task_event_group_signal(&context->events, context->locationSubscription.bit);
    task_event_group_signal(&context->events, context->wakeBit);
    lv_label_set_text(context->settingsStatus, tr("Waiting for a location fix..."));
    lv_obj_set_style_text_color(context->settingsStatus, context->textColor, 0);
}


void rebuildSavedList(Context* context) {
    if (context->savedList == nullptr) {
        return;
    }
    lv_obj_clean(context->savedList);
    for (int index = 0; index < context->savedCount; index++) {
        context->savedChoices[index].context = context;
        context->savedChoices[index].index = index;

        lv_obj_t* row = createRow(context->savedList, true);
        lv_obj_set_style_pad_column(row, layoutGap(context), 0);

        lv_obj_t* select = lvgl_text_button_create(row);
        lv_obj_set_height(select, LV_SIZE_CONTENT);
        lv_obj_add_event_cb(select, onSavedLocationClicked, LV_EVENT_CLICKED, &context->savedChoices[index]);
        lv_obj_t* name = lv_label_create(select);
        lv_label_set_text(name, context->savedLocations[index].name);
        if (index == context->selectedLocation) {
            lv_obj_set_style_text_color(name, context->primary, 0);
        }

        lv_obj_t* remove = lvgl_icon_button_create(row);
        lv_obj_set_size(remove, 32, 32);
        lv_obj_add_event_cb(remove, onDeleteLocationClicked, LV_EVENT_CLICKED, &context->savedChoices[index]);
        lv_obj_t* icon = lv_label_create(remove);
        lv_obj_set_style_text_font(icon, lvgl_get_shared_icon_default_font(), 0);
        lv_label_set_text(icon, LVGL_ICON_SHARED_DELETE);
        lv_obj_center(icon);
        lvgl_grid_navigation_add(row);
    }
}


void createSettingsView(Context* context, lv_obj_t* parent) {
    const int gap = layoutGap(context);
    const int padding = layoutPadding(context);
    context->settingsView = lv_obj_create(parent);
    lv_obj_remove_style_all(context->settingsView);
    lv_obj_set_width(context->settingsView, LV_PCT(100));
    lv_obj_set_flex_grow(context->settingsView, 1);
    lv_obj_set_flex_flow(context->settingsView, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->settingsView, 0, 0);
    lv_obj_set_style_pad_row(context->settingsView, gap, 0);
    lv_obj_set_scroll_dir(context->settingsView, LV_DIR_VER);
    lv_obj_set_hidden(context->settingsView, true);

    lv_obj_t* card = lvgl_card_create(context->settingsView);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(card, padding, 0);
    lv_obj_set_style_pad_row(card, gap, 0);

    createLabel(card, tr("Location"), FONT_SIZE_SMALL, context->primary);

    lv_obj_t* searchRow = createRow(card, true);
    lv_obj_set_style_pad_column(searchRow, gap, 0);
    context->searchField = createTextField(searchRow, tr("Search a place"));
    lv_obj_add_event_cb(context->searchField, onSearchClicked, LV_EVENT_READY, context);
    context->searchButton = lv_button_create(searchRow);
    lv_obj_set_size(context->searchButton, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(context->searchButton, LV_FLEX_FLOW_ROW);
    lv_obj_add_event_cb(context->searchButton, onSearchClicked, LV_EVENT_CLICKED, context);
    lv_obj_t* searchLabel = lv_label_create(context->searchButton);
    lv_label_set_text(searchLabel, tr("Search"));
    lv_obj_center(searchLabel);

    lv_obj_t* fields = lv_obj_create(card);
    lv_obj_remove_style_all(fields);
    lv_obj_set_width(fields, LV_PCT(100));
    lv_obj_set_height(fields, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(fields, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(fields, context->wide ? 8 : 4, 0);

    const int labelWidth = context->wide ? 170 : 150;
    struct FieldSpec {
        const char* caption;
        lv_obj_t** field;
        const char* placeholder;
    };
    FieldSpec specs[] = {
        { tr("Name"), &context->nameField, nullptr },
        { tr("Latitude"), &context->latitudeField, nullptr },
        { tr("Longitude"), &context->longitudeField, nullptr },
    };
    for (const auto& spec : specs) {
        lv_obj_t* row = createRow(fields);
        lv_obj_set_style_pad_column(row, gap, 0);
        lv_obj_t* label = createLabel(row, spec.caption, FONT_SIZE_SMALL);
        lv_obj_set_width(label, labelWidth);
        *spec.field = createTextField(row, spec.placeholder);
    }

    lv_obj_t* locateRow = createRow(card);
    lv_obj_t* locateButton = lvgl_text_button_create(locateRow);
    lv_obj_set_height(locateButton, LV_SIZE_CONTENT);
    lv_obj_add_event_cb(locateButton, onUseLocationClicked, LV_EVENT_CLICKED, context);
    lv_obj_t* locateLabel = lv_label_create(locateButton);
    lv_label_set_text(locateLabel, tr("Use my location"));
    lvgl_grid_navigation_add(locateRow);

    createLabel(card, tr("Saved locations"), FONT_SIZE_SMALL, context->primary);
    context->savedList = lv_obj_create(card);
    lv_obj_remove_style_all(context->savedList);
    lv_obj_set_width(context->savedList, LV_PCT(100));
    lv_obj_set_height(context->savedList, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(context->savedList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->savedList, 0, 0);
    lv_obj_set_style_pad_row(context->savedList, 2, 0);

    createLabel(card, tr("Units and refresh"), FONT_SIZE_SMALL, context->primary);

    static const char* const unitOptions[] = { tr_noop("Celsius"), tr_noop("Fahrenheit") };
    static int unitValues[] = { 0, 1 };
    createChipGroup(context, card, tr("Units"), unitOptions, 2, context->unitChips, context->unitChoices, onUnitChip, unitValues);

    static const char* const refreshOptions[] = {
        tr_noop("5 minutes"), tr_noop("10 minutes"), tr_noop("30 minutes"),
    };
    createChipGroup(
        context,
        card,
        tr("Refresh every"),
        refreshOptions,
        3,
        context->refreshChips,
        context->refreshChoices,
        onRefreshChip,
        REFRESH_OPTIONS
    );

    lv_obj_t* applyRow = createRow(card);
    lv_obj_set_flex_align(applyRow, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t* applyButton = lv_button_create(applyRow);
    context->applyButton = applyButton;
    lv_obj_set_width(applyButton, LV_PCT(100));
    lv_obj_set_height(applyButton, LV_SIZE_CONTENT);
    lv_obj_add_event_cb(applyButton, onApplyClicked, LV_EVENT_CLICKED, context);
    lv_obj_t* applyLabel = lv_label_create(applyButton);
    lv_label_set_text(applyLabel, tr("Apply"));
    lv_obj_center(applyLabel);
    lvgl_grid_navigation_add(applyRow);

    context->settingsStatus = createLabel(card, "", FONT_SIZE_SMALL, context->errorColor);
    lv_obj_set_width(context->settingsStatus, LV_PCT(100));
    lv_label_set_long_mode(context->settingsStatus, LV_LABEL_LONG_MODE_WRAP);
}

