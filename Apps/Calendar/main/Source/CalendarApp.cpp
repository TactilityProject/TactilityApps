#include "CalendarApp.h"

#include "DayButton.h"
#include "WeekStrip.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/paths.h>
#include <lvgl/lvgl.h>
#include <lvgl/devices/indev.h>
#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/icons/shared.h>
#include <lvgl/widgets/chip.h>
#include <lvgl/widgets/sliderbox.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/dialog.h>
#include <lvgl_window_manager/system_bars.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/error.h>
#include <tactility/preferences.h>
#include <esp_random.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

namespace {

constexpr const char* APP_ID = "tactility.calendar";
constexpr const char* SETTINGS_FILE = "settings.properties";
constexpr uint32_t REQUEST_SAVE = 1U;
constexpr uint32_t REQUEST_SYNC = 2U;
constexpr uint32_t REQUEST_SAVE_EVENT = 4U;
constexpr uint32_t REQUEST_LOAD_EVENT = 8U;
constexpr int MINUTE_STEP = 5;
// Times before this are not the device clock, so an event would be stamped with a wrong date.
constexpr time_t CLOCK_VALID_AFTER = 1735689600;
// Screens of at least this size show the month next to the list.
constexpr int32_t SPLIT_MIN_LONG_SIDE = 480;
constexpr int32_t SPLIT_MIN_SHORT_SIDE = 270;
// Horizontal movement on the week strip that counts as a swipe.
constexpr int32_t SWIPE_DISTANCE = 40;

bool getAppFilePath(const char* filename, char* path, size_t size) {
    return app_paths_get_user_data_path(APP_ID, filename, path, size) == ERROR_NONE;
}

bool getSettingsPath(char* path, size_t size) {
    return getAppFilePath(SETTINGS_FILE, path, size);
}

void copyText(char* target, size_t size, const char* source) {
    if (size == 0) return;
    snprintf(target, size, "%s", source == nullptr ? "" : source);
}

void createCacheIdentity(char* output, size_t size) {
    snprintf(output, size, "%08x%08x",
             static_cast<unsigned>(esp_random()),
             static_cast<unsigned>(esp_random()));
}

void signalRequest(CalendarContext* context, uint32_t request) {
    context->requests.fetch_or(request);
    task_event_group_signal(context->eventGroup, context->requestBit);
}

void invalidateCalendarData(CalendarContext* context);
void refreshEventList(CalendarContext* context);
void refreshAll(CalendarContext* context);
void onEventRowClicked(lv_event_t* event);
void setStatusLocked(CalendarContext* context, const char* status, bool dismissAfterTimeout);
void refreshEventForm(CalendarContext* context);
void closeEventForm(CalendarContext* context);
void closeEventFormOrWarn(CalendarContext* context);
void setEventFormStatus(CalendarContext* context, const char* text);
void refreshDatePicker(CalendarContext* context);
void changePickerMonth(CalendarContext* context, int offset);
void closeDatePicker(CalendarContext* context);

CalendarDate selectedDate(const CalendarContext* context) {
    return context->followToday ? context->shownToday : context->selectedDate;
}

bool hasFullCalendar(const CalendarContext* context) {
    return context->fullCalendarAvailable &&
        context->fullCalendarGeneration == context->settingsGeneration.load();
}

bool listVisible(const CalendarContext* context) {
    return !context->settingsVisible && (context->splitLayout || context->page == CalendarPage::Agenda);
}

// The full calendar, or else the upcoming report, which has the 30 days from its sync. nullptr without either.
const std::vector<CalendarEvent>* knownEvents(const CalendarContext* context) {
    if (hasFullCalendar(context)) return &context->events;
    if (context->upcomingEventsGeneration == context->settingsGeneration.load() &&
        context->upcomingWindowStart[0] != '\0') {
        return &context->upcomingEvents;
    }
    return nullptr;
}

void setToolbarButton(lv_obj_t* button, bool visible) {
    lv_obj_set_hidden(button, !visible);
}

void refreshToolbar(CalendarContext* context) {
    if (context->toolbar == nullptr) return;
    const bool content = !context->settingsVisible && !context->eventFormVisible;
    const bool monthPage = !context->splitLayout && context->page == CalendarPage::Month;
    const bool monthShown = context->splitLayout || monthPage;
    const CalendarDate today = context->shownToday;
    const bool away = !context->followToday ||
        (monthShown && (context->displayYear != today.year || context->displayMonth != today.month));

    setToolbarButton(context->todayButton, content && away);
    setToolbarButton(context->settingsButton, !context->eventFormVisible);
    const bool canAdd = content && !context->eventUploading && !context->eventLoading;
    setToolbarButton(context->nextButton, content && monthShown);
    if (context->splitLayout) {
        setToolbarButton(context->previousButton, content);
        setToolbarButton(context->addEventButton, canAdd);
    } else {
        // The previous button adds an event on the agenda page.
        setToolbarButton(context->previousButton, monthPage ? content : canAdd);
        lv_label_set_text(lv_obj_get_child(context->previousButton, 0),
            monthPage ? LVGL_ICON_SHARED_KEYBOARD_ARROW_LEFT : LVGL_ICON_SHARED_ADD);
        setToolbarButton(context->viewButton, content);
        lv_label_set_text(lv_obj_get_child(context->viewButton, 0),
            monthPage ? LVGL_ICON_SHARED_LISTS : LVGL_ICON_SHARED_CALENDAR_MONTH);
    }

    std::string title = tr("Calendar");
    if (context->eventFormVisible) {
        title = context->eventDraft.editing ? tr("Edit event") : tr("New event");
    } else if (content && monthShown) {
        title = calendarMonthLabel(context->displayYear, context->displayMonth);
    } else if (content && context->weekStrip != nullptr) {
        const CalendarDate selected = selectedDate(context);
        title = calendarMonthLabel(selected.year, selected.month);
    } else if (content && !context->followToday) {
        // Without a grid or a strip, only the title shows which day was picked.
        title = calendarDayLabel(context->selectedDate, today);
    }
    // After the buttons, because the title takes the room that they leave.
    lvgl_toolbar_set_title(context->toolbar, title.c_str());
}

void refreshVisibility(CalendarContext* context) {
    if (context->contentPanel == nullptr || context->settingsPanel == nullptr) return;
    lv_obj_set_hidden(context->contentPanel, context->settingsVisible || context->eventFormVisible);
    lv_obj_set_hidden(context->settingsPanel, !context->settingsVisible);
    if (context->eventForm.panel != nullptr) {
        const bool picking = context->eventFormVisible && context->dateTarget != CalendarDateTarget::None;
        lv_obj_set_hidden(context->eventForm.panel, !context->eventFormVisible || picking);
        lv_obj_set_hidden(context->eventForm.picker, !picking);
        refreshEventForm(context);
    }
    if (!context->splitLayout) {
        const bool monthPage = context->page == CalendarPage::Month;
        lv_obj_set_hidden(context->monthGrid.panel, !monthPage);
        lv_obj_set_hidden(context->agendaPanel, monthPage);
        if (context->weekStrip != nullptr) lv_obj_set_hidden(context->weekStrip, monthPage);
    }
    refreshToolbar(context);
    refreshDatePicker(context);
}

void focusContent(CalendarContext* context) {
    lv_obj_t* focus = !context->splitLayout && context->page == CalendarPage::Month
        ? context->monthGrid.days : context->agendaPanel;
    if (focus == nullptr) return;
    lv_group_focus_obj(focus);
    if (focus == context->monthGrid.days) monthGridFocusSelected(context->monthGrid, selectedDate(context));
}

void showSettings(CalendarContext* context, bool visible) {
    context->settingsVisible = visible;
    refreshVisibility(context);
    if (!visible) focusContent(context);
}

void copySettingsFromWidgets(CalendarContext* context) {
    if (context->urlInput == nullptr) return;
    const char* calendarUrl = lv_textarea_get_text(context->urlInput);
    const char* username = lv_textarea_get_text(context->usernameInput);
    const char* password = lv_textarea_get_text(context->passwordInput);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(context->settingsMutex);
        changed = strcmp(context->calendarUrl, calendarUrl) != 0 ||
            strcmp(context->username, username) != 0 ||
            strcmp(context->password, password) != 0;
        copyText(context->calendarUrl, sizeof(context->calendarUrl), calendarUrl);
        copyText(context->username, sizeof(context->username), username);
        copyText(context->password, sizeof(context->password), password);
        if (changed) {
            createCacheIdentity(context->cacheIdentity, sizeof(context->cacheIdentity));
            context->settingsGeneration.fetch_add(1);
        }
    }
    if (changed) invalidateCalendarData(context);
}

CalendarSyncSettings getCalendarSyncSettings(CalendarContext* context,
                                              uint32_t* generation = nullptr) {
    std::lock_guard<std::mutex> lock(context->settingsMutex);
    CalendarSyncSettings settings {};
    copyText(settings.calendarUrl, sizeof(settings.calendarUrl), context->calendarUrl);
    copyText(settings.username, sizeof(settings.username), context->username);
    copyText(settings.password, sizeof(settings.password), context->password);
    copyText(settings.cacheIdentity, sizeof(settings.cacheIdentity), context->cacheIdentity);
    if (generation != nullptr) *generation = context->settingsGeneration.load();
    return settings;
}

void onClose(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    // On the calendar of the event form, the button goes back to the form.
    if (context->eventFormVisible && context->dateTarget != CalendarDateTarget::None) {
        closeDatePicker(context);
        return;
    }
    if (context->eventFormVisible) {
        closeEventFormOrWarn(context);
        return;
    }
    app_event_emit_close(context->appInstanceId);
}

void onOpenSettings(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    if (context->eventFormVisible) return;
    showSettings(context, true);
}

void onCancelSettings(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    const CalendarSyncSettings settings = getCalendarSyncSettings(context);
    lv_textarea_set_text(context->urlInput, settings.calendarUrl);
    lv_textarea_set_text(context->usernameInput, settings.username);
    lv_textarea_set_text(context->passwordInput, settings.password);
    showSettings(context, false);
}

void onSaveSettings(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    copySettingsFromWidgets(context);
    showSettings(context, false);
    signalRequest(context, REQUEST_SAVE);
}

void onDayClicked(lv_event_t* event);

void refreshMonth(CalendarContext* context) {
    if (context->monthGrid.days == nullptr) return;
    // A hidden grid has no size: it is filled when it is shown.
    if (!context->splitLayout && context->page != CalendarPage::Month) return;

    std::vector<CalendarEvent> monthEvents;
    if (const auto* events = knownEvents(context)) {
        calendarExpandEventsForMonth(*events, context->displayYear,
                                     context->displayMonth, monthEvents);
    }
    monthGridFill(context->monthGrid, context->displayYear, context->displayMonth, monthEvents,
                  selectedDate(context), context->shownToday, onDayClicked, context);
}

void refreshWeekStrip(CalendarContext* context) {
    if (context->weekStrip == nullptr) return;
    const CalendarDate selected = selectedDate(context);
    const CalendarDate monday = calendarAddDays(selected, -calendarWeekday(selected));
    char start[11] {};
    char end[11] {};
    calendarDateKey(monday, start);
    calendarDateKey(calendarAddDays(monday, 7), end);
    std::vector<CalendarEvent> weekEvents;
    if (const auto* events = knownEvents(context)) {
        calendarExpandEventsForDateRange(*events, start, end, weekEvents);
    }
    weekStripFill(context->weekStrip, weekEvents, selected, context->shownToday);
}

void refreshAll(CalendarContext* context) {
    refreshVisibility(context);
    refreshMonth(context);
    refreshWeekStrip(context);
    refreshEventList(context);
}

// Updates the date of "today", and what follows it.
bool updateToday(CalendarContext* context) {
    const CalendarDate today = calendarToday();
    if (today == context->shownToday) return false;
    // A month that the user browsed to stays.
    const bool showsTodayMonth = context->shownToday.year == 0 ||
        (context->displayYear == context->shownToday.year &&
         context->displayMonth == context->shownToday.month);
    context->shownToday = today;
    if (context->followToday && showsTodayMonth) {
        context->displayYear = today.year;
        context->displayMonth = today.month;
    }
    return true;
}

// Shows the selection without rebuilding the month grid, so that this can be called from a click on it.
void showSelection(CalendarContext* context) {
    const CalendarDate date = selectedDate(context);
    context->displayYear = date.year;
    context->displayMonth = date.month;
    if (context->monthGrid.days != nullptr) {
        monthGridSelect(context->monthGrid, date, context->shownToday);
    }
    refreshWeekStrip(context);
    refreshToolbar(context);
    refreshEventList(context);
    if (context->agendaPanel != nullptr) lv_obj_scroll_to_y(context->agendaPanel, 0, LV_ANIM_OFF);
}

// A picked day is shown in full, also when it is today.
void selectDate(CalendarContext* context, const CalendarDate& date) {
    context->followToday = false;
    context->selectedDate = date;
    showSelection(context);
}

void invalidateCalendarData(CalendarContext* context) {
    if (context->statusTimer != nullptr) {
        lv_timer_delete(context->statusTimer);
        context->statusTimer = nullptr;
    }
    context->statusShouldExpire = false;
    context->events.clear();
    context->upcomingEvents.clear();
    context->fullCalendarAvailable = false;
    context->fullCalendarHasTiming = false;
    context->upcomingWindowStart[0] = '\0';
    context->upcomingWindowEnd[0] = '\0';
    copyText(context->status, sizeof(context->status),
             tr("Calendar changed. Sync to load its events."));
    if (context->statusLabel != nullptr) {
        lv_label_set_text(context->statusLabel, context->status);
        lv_obj_clear_flag(context->statusLabel, LV_OBJ_FLAG_HIDDEN);
    }
    refreshMonth(context);
    refreshWeekStrip(context);
    refreshEventList(context);
}

void setCalendarPage(CalendarContext* context, CalendarPage page) {
    const bool opensMonth = page == CalendarPage::Month && context->page != CalendarPage::Month;
    context->page = page;
    context->settingsVisible = false;
    context->eventFormVisible = false;
    if (opensMonth) {
        const CalendarDate selected = selectedDate(context);
        context->displayYear = selected.year;
        context->displayMonth = selected.month;
    }
    refreshAll(context);
    focusContent(context);
}

void changeMonth(CalendarContext* context, int offset) {
    const CalendarDate shown {context->displayYear, context->displayMonth, 1};
    const CalendarDate target = calendarAddMonths(shown, offset);
    if (target.year < 1000 || target.year > 9999) return;
    if (context->splitLayout) {
        // The list is next to the grid, so the selection moves along.
        selectDate(context, calendarAddMonths(selectedDate(context), offset));
    } else {
        context->displayYear = target.year;
        context->displayMonth = target.month;
        refreshToolbar(context);
    }
    refreshMonth(context);
}

void onDayClicked(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    selectDate(context, dayButtonDate(lv_event_get_current_target_obj(event)));
    if (!context->splitLayout && context->page == CalendarPage::Month) {
        context->page = CalendarPage::Agenda;
        refreshVisibility(context);
        focusContent(context);
    }
}

void onStripPressed(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    lv_indev_t* indev = lv_indev_active();
    if (indev != nullptr) lv_indev_get_point(indev, &context->stripPressPoint);
    context->stripPressDate = dayButtonDate(lv_event_get_current_target_obj(event));
}

// A day of the week strip was released: a horizontal swipe changes the week, anything else selects the day.
void onStripClicked(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    lv_indev_t* indev = lv_indev_active();
    if (indev != nullptr && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
        lv_point_t point {};
        lv_indev_get_point(indev, &point);
        const int32_t distance = point.x - context->stripPressPoint.x;
        if (std::abs(distance) >= SWIPE_DISTANCE) {
            selectDate(context, calendarAddDays(selectedDate(context), distance < 0 ? 7 : -7));
            return;
        }
        // The date under the finger when it came down: the strip moves along when the day changes.
        selectDate(context, context->stripPressDate);
        return;
    }
    selectDate(context, dayButtonDate(lv_event_get_current_target_obj(event)));
}

void onToday(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    context->followToday = true;
    showSelection(context);
    refreshMonth(context);
    // The button hides itself.
    focusContent(context);
}

void onPreviousMonth(lv_event_t* event) {
    changeMonth(static_cast<CalendarContext*>(lv_event_get_user_data(event)), -1);
}

void onNextMonth(lv_event_t* event) {
    changeMonth(static_cast<CalendarContext*>(lv_event_get_user_data(event)), 1);
}

void onToggleView(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
    setCalendarPage(context, context->page == CalendarPage::Month ? CalendarPage::Agenda : CalendarPage::Month);
}

void onPreviousPage(void* userData) {
    auto* context = static_cast<CalendarContext*>(userData);
    if (context->eventFormVisible && context->dateTarget != CalendarDateTarget::None) {
        changePickerMonth(context, -1);
        return;
    }
    if (context->eventFormVisible) return;
    if (context->splitLayout) {
        if (context->settingsVisible) showSettings(context, false);
        changeMonth(context, -1);
    } else {
        setCalendarPage(context, CalendarPage::Month);
    }
}

void onNextPage(void* userData) {
    auto* context = static_cast<CalendarContext*>(userData);
    if (context->eventFormVisible && context->dateTarget != CalendarDateTarget::None) {
        changePickerMonth(context, 1);
        return;
    }
    if (context->eventFormVisible) return;
    if (context->splitLayout) {
        if (context->settingsVisible) showSettings(context, false);
        changeMonth(context, 1);
    } else {
        setCalendarPage(context, CalendarPage::Agenda);
    }
}

void requestCalendarSync(CalendarContext* context) {
    if (context->settingsVisible) {
        copySettingsFromWidgets(context);
        showSettings(context, false);
        signalRequest(context, REQUEST_SAVE | REQUEST_SYNC);
    } else {
        signalRequest(context, REQUEST_SYNC);
    }
}

void onSyncMainAction(void* userData) {
    requestCalendarSync(static_cast<CalendarContext*>(userData));
}

void addInput(lv_obj_t* parent, const char* labelText, const char* placeholder, const char* value,
              uint32_t maxLength, bool password, lv_obj_t** output) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, labelText);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), 0);

    lv_obj_t* input = lv_textarea_create(parent);
    lv_textarea_set_one_line(input, true);
    lv_textarea_set_max_length(input, maxLength);
    lv_textarea_set_placeholder_text(input, placeholder);
    lv_textarea_set_text(input, value);
    lv_textarea_set_password_mode(input, password);
    lv_obj_set_width(input, LV_PCT(100));
    *output = input;
}

void createButton(lv_obj_t* parent, const char* text, lv_event_cb_t callback, CalendarContext* context) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_size(button, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, context);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
}

lv_obj_t* addToolbarButton(lv_obj_t* toolbar, const char* icon, lv_event_cb_t callback, CalendarContext* context) {
    lv_obj_t* button = lvgl_toolbar_add_text_button_action(toolbar, icon, callback, context);
    lv_obj_set_style_text_font(button, lvgl_get_shared_icon_default_font(), 0);
    return button;
}

CalendarContext* contextOf(lv_event_t* event) {
    return static_cast<CalendarContext*>(lv_event_get_user_data(event));
}

// The position of a chip in its row, stored on the chip.
uint32_t eventChipIndex(lv_event_t* event) {
    auto* chip = static_cast<lv_obj_t*>(lv_event_get_target(event));
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(chip)));
}

lv_obj_t* createEventBox(lv_obj_t* parent, lv_flex_flow_t flow) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, flow);
    lv_obj_set_style_pad_gap(box, LV_DPX(6), LV_PART_MAIN);
    lv_obj_set_scrollable(box, false);
    return box;
}

// A row of widgets that the arrow keys move within.
lv_obj_t* createEventRow(lv_obj_t* parent) {
    lv_obj_t* row = createEventBox(parent, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lvgl_grid_navigation_add(row);
    return row;
}

lv_obj_t* createFormLabel(lv_obj_t* parent, const char* text) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(label, LV_PCT(100));
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), 0);
    return label;
}

void createIconButton(lv_obj_t* parent, const char* icon, lv_event_cb_t callback, CalendarContext* context) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, context);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, lvgl_get_shared_icon_default_font(), 0);
}

lv_obj_t* createEventChip(lv_obj_t* row, const char* text, uint32_t index, lv_event_cb_t callback,
                          CalendarContext* context) {
    lv_obj_t* chip = lvgl_chip_create(row);
    lv_obj_set_user_data(chip, reinterpret_cast<void*>(static_cast<uintptr_t>(index)));
    lv_obj_t* label = lv_label_create(chip);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_add_event_cb(chip, callback, LV_EVENT_SHORT_CLICKED, context);
    return chip;
}

lv_obj_t* createEventSlider(lv_obj_t* parent, const char* label, int32_t min, int32_t max, int32_t step,
                            lv_event_cb_t callback, CalendarContext* context) {
    createFormLabel(parent, label);
    lv_obj_t* box = lvgl_sliderbox_create(parent, min, max, step, min);
    lv_obj_set_width(box, LV_PCT(100));
    lvgl_sliderbox_add_value_changed_cb(box, callback, context);
    return box;
}

void setEventFormStatus(CalendarContext* context, const char* text) {
    lv_obj_t* status = context->eventForm.status;
    if (status == nullptr) return;
    lv_label_set_text(status, text);
    lv_obj_set_hidden(status, text[0] == '\0');
}

// Why the draft can't be uploaded, or nullptr.
// What a stored event already has is only checked once the user changes it.
const char* eventDraftProblem(const CalendarEventDraft& draft, const CalendarEventDraft& original) {
    const bool titleEdited = !draft.editing || strcmp(draft.title, original.title) != 0;
    const bool timesEdited = !draft.editing || draft.allDay != original.allDay ||
        draft.startMinutes != original.startMinutes || draft.endMinutes != original.endMinutes;
    const bool ruleEdited = !draft.editing || draft.date != original.date || draft.repeat != original.repeat ||
        draft.repeatEnd != original.repeatEnd || draft.until != original.until;
    const bool thisOnly = draft.partOfSeries && draft.scope == CalendarEventScope::This;
    if (titleEdited && draft.title[0] == '\0') return tr("Enter a title for the event.");
    if (timesEdited && !draft.allDay && draft.endDayOffset == 0 && !draft.endZoneDiffers &&
        draft.endMinutes <= draft.startMinutes) {
        return tr("The end must be after the start.");
    }
    // The end of all events is checked against the start of the series when it is saved.
    const bool seriesRule = draft.editing && draft.partOfSeries;
    if (ruleEdited && !thisOnly && !seriesRule && draft.repeat != CalendarRepeat::None &&
        draft.repeat != CalendarRepeat::Custom && draft.repeatEnd == CalendarRepeatEnd::Until) {
        char start[11] {};
        char until[11] {};
        calendarDateKey(draft.date, start);
        calendarDateKey(draft.until, until);
        if (strcmp(until, start) < 0) return tr("The end date must not be before the start.");
    }
    return nullptr;
}

bool sameEventInput(const CalendarEventDraft& left, const CalendarEventDraft& right) {
    if (strcmp(left.title, right.title) != 0 || left.date != right.date ||
        left.startMinutes != right.startMinutes || left.endMinutes != right.endMinutes ||
        left.allDay != right.allDay || left.repeat != right.repeat) {
        return false;
    }
    // Without repetition, the form hides the other repeat settings.
    return left.repeat == CalendarRepeat::None || (left.interval == right.interval &&
        left.weekdays == right.weekdays && left.repeatEnd == right.repeatEnd &&
        left.count == right.count && left.until == right.until);
}

// Shows what the draft implies: which rows are visible, which chips are selected, and the dates.
void refreshEventForm(CalendarContext* context) {
    CalendarEventForm& form = context->eventForm;
    // A closed form has no draft, so it has no dates to show.
    if (form.panel == nullptr || !context->eventFormVisible) return;
    const CalendarEventDraft& draft = context->eventDraft;
    const bool thisOnly = draft.partOfSeries && draft.scope == CalendarEventScope::This;
    const bool repeating = !thisOnly && draft.repeat != CalendarRepeat::None && draft.repeat != CalendarRepeat::Custom;

    lv_obj_set_hidden(form.scopeBox, !draft.partOfSeries);
    lv_obj_set_hidden(form.repeatBox, thisOnly);
    lv_obj_set_hidden(form.customChip, context->originalEvent.repeat != CalendarRepeat::Custom || !draft.editing);
    lv_obj_set_hidden(form.zoneLabel, draft.zone[0] == '\0' || draft.allDay);
    lv_obj_set_hidden(form.spanLabel, draft.endDayOffset == 0);
    for (uint32_t i = 0; i < 2; ++i) {
        lv_obj_set_state(form.scopeChips[i], LV_STATE_CHECKED, i == static_cast<uint32_t>(draft.scope));
    }
    lv_obj_set_state(form.customChip, LV_STATE_CHECKED, draft.repeat == CalendarRepeat::Custom);
    lv_obj_set_hidden(form.timeBox, draft.allDay);
    lv_obj_set_hidden(form.intervalRow, !repeating);
    lv_obj_set_hidden(form.weekdayRow, !repeating || draft.repeat != CalendarRepeat::Weekly);
    lv_obj_set_hidden(form.endRow, !repeating);
    // Both are inside endRow, which is hidden when nothing repeats.
    lv_obj_set_hidden(form.countRow, draft.repeatEnd != CalendarRepeatEnd::Count);
    lv_obj_set_hidden(form.untilRow, draft.repeatEnd != CalendarRepeatEnd::Until);

    lv_label_set_text(form.dateLabel, calendarDayLabel(draft.date, context->shownToday).c_str());
    lv_label_set_text(form.untilLabel, calendarDayLabel(draft.until, context->shownToday).c_str());
    lv_obj_set_state(form.allDaySwitch, LV_STATE_CHECKED, draft.allDay);
    for (uint32_t i = 0; i < 5; ++i) {
        lv_obj_set_state(form.repeatChips[i], LV_STATE_CHECKED, i == static_cast<uint32_t>(draft.repeat));
    }
    for (uint32_t i = 0; i < 7; ++i) {
        lv_obj_set_state(form.weekdayChips[i], LV_STATE_CHECKED, (draft.weekdays & (1U << i)) != 0);
    }
    for (uint32_t i = 0; i < 3; ++i) {
        lv_obj_set_state(form.endChips[i], LV_STATE_CHECKED, i == static_cast<uint32_t>(draft.repeatEnd));
    }
    lv_obj_set_state(form.saveButton, LV_STATE_DISABLED, context->eventUploading);
}

void showEventTimes(CalendarContext* context) {
    const CalendarEventDraft& draft = context->eventDraft;
    const int values[4] = {draft.startMinutes / 60, draft.startMinutes % 60, draft.endMinutes / 60, draft.endMinutes % 60};
    for (uint32_t i = 0; i < 4; ++i) {
        lv_label_set_text_fmt(context->eventForm.timeValues[i], "%02d", values[i]);
    }
}

// Writes the draft into the widgets that the user edits directly.
void loadEventForm(CalendarContext* context) {
    CalendarEventForm& form = context->eventForm;
    if (form.panel == nullptr) return;
    const CalendarEventDraft& draft = context->eventDraft;
    form.loading = true;
    lv_textarea_set_text(form.titleInput, draft.title);
    showEventTimes(context);
    lvgl_sliderbox_set_value(form.intervalBox, draft.interval, LV_ANIM_OFF);
    lvgl_sliderbox_set_value(form.countBox, draft.count, LV_ANIM_OFF);
    char text[96] {};
    snprintf(text, sizeof(text), tr("Time zone: %s"), draft.zone);
    lv_label_set_text(form.zoneLabel, text);
    if (draft.endDayOffset == 1) {
        snprintf(text, sizeof(text), "%s", tr("Ends the day after it starts"));
    } else {
        snprintf(text, sizeof(text), tr("Ends %d days after it starts"), draft.endDayOffset);
    }
    lv_label_set_text(form.spanLabel, text);
    form.loading = false;
    refreshEventForm(context);
}

// While an event uploads, edits are refused and the widgets show the uploaded draft again.
bool refuseEditWhileUploading(CalendarContext* context) {
    if (!context->eventUploading) return false;
    loadEventForm(context);
    return true;
}

void onEventTitleChanged(lv_event_t* event) {
    auto* context = contextOf(event);
    if (context->eventForm.loading || refuseEditWhileUploading(context)) return;
    lv_obj_t* input = context->eventForm.titleInput;
    // The input limits characters, the draft limits bytes. Deleting sends this event again.
    if (strlen(lv_textarea_get_text(input)) >= sizeof(context->eventDraft.title)) {
        lv_textarea_delete_char(input);
        return;
    }
    calendarCopyText(context->eventDraft.title, sizeof(context->eventDraft.title), lv_textarea_get_text(input));
}

void onEventTitleReady(lv_event_t* event) {
    lv_obj_t* row = contextOf(event)->eventForm.dateRow;
    lvgl_grid_navigation_focus_without_touch(row, lv_obj_get_child(row, 0));
}

void onEventAllDayChanged(lv_event_t* event) {
    auto* context = contextOf(event);
    if (refuseEditWhileUploading(context)) return;
    context->eventDraft.allDay = lv_obj_has_state(context->eventForm.allDaySwitch, LV_STATE_CHECKED);
    refreshEventForm(context);
}

// A time button holds the index of its value times 2, plus 1 when it counts up.
void onEventTimeStep(lv_event_t* event) {
    auto* context = contextOf(event);
    if (refuseEditWhileUploading(context)) return;
    auto* button = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
    const auto data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(button)));
    const bool up = (data & 1U) != 0;
    int& minutes = data / 2 < 2 ? context->eventDraft.startMinutes : context->eventDraft.endMinutes;
    int hour = minutes / 60;
    int minute = minutes % 60;
    if ((data / 2) % 2 == 0) {
        hour = (hour + (up ? 1 : 23)) % 24;
    } else if (up) {
        // To the next step, also from a loaded time between two steps.
        minute = (minute / MINUTE_STEP + 1) * MINUTE_STEP % 60;
    } else {
        minute = ((minute + MINUTE_STEP - 1) / MINUTE_STEP * MINUTE_STEP + 60 - MINUTE_STEP) % 60;
    }
    minutes = hour * 60 + minute;
    calendarUpdateDraftEndDay(context->eventDraft, context->originalEvent);
    showEventTimes(context);
    refreshEventForm(context);
}

// The width of an hour or minute column. It follows the font, so that two pickers fit on a narrow screen.
int32_t timeColumnWidth() {
    return static_cast<int32_t>(lvgl_get_text_font_height(FONT_SIZE_DEFAULT)) * 7 / 4;
}

void createTimeButton(lv_obj_t* picker, const char* icon, int32_t column, int32_t row, uint32_t data,
                      CalendarContext* context) {
    lv_obj_t* button = lv_button_create(picker);
    // The theme's button padding would make the columns wider than the values need.
    lv_obj_set_size(button, timeColumnWidth(), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
    lv_obj_set_grid_cell(button, LV_GRID_ALIGN_CENTER, column, 1, LV_GRID_ALIGN_CENTER, row, 1);
    lv_obj_set_user_data(button, reinterpret_cast<void*>(static_cast<uintptr_t>(data)));
    // Only the chevron shows, until the button is pressed or focused.
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(button, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(button, lv_obj_get_style_text_color(picker, LV_PART_MAIN), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(button, lv_theme_get_color_primary(picker), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(button, lv_theme_get_color_primary(picker), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_bg_opa(button, LV_OPA_30, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(button, onEventTimeStep, LV_EVENT_SHORT_CLICKED, context);
    lv_obj_add_event_cb(button, onEventTimeStep, LV_EVENT_LONG_PRESSED_REPEAT, context);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, lvgl_get_shared_icon_default_font(), 0);
    lv_obj_center(label);
}

lv_obj_t* createTimeValue(lv_obj_t* picker, int32_t column) {
    lv_obj_t* box = lv_obj_create(picker);
    lv_obj_set_size(box, timeColumnWidth(), LV_SIZE_CONTENT);
    lv_obj_set_grid_cell(box, LV_GRID_ALIGN_CENTER, column, 1, LV_GRID_ALIGN_CENTER, 1, 1);
    lv_obj_set_style_pad_hor(box, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(box, LV_DPX(3), LV_PART_MAIN);
    lv_obj_set_scrollable(box, false);
    // The arrow keys only stop on the buttons.
    lv_obj_set_clickable(box, false);
    lv_obj_t* value = lv_label_create(box);
    lv_obj_center(value);
    return value;
}

// Hour and minute between a button that counts up and one that counts down. firstValue is the hour's index.
void createTimePicker(CalendarContext* context, lv_obj_t* parent, const char* label, uint32_t firstValue) {
    static const int32_t COLUMNS[] = {LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST};
    static const int32_t ROWS[] = {LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST};
    lv_obj_t* box = createEventBox(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t* title = lv_label_create(box);
    lv_label_set_text(title, label);

    lv_obj_t* picker = lv_obj_create(box);
    lv_obj_remove_style_all(picker);
    lv_obj_set_size(picker, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_grid_dsc_array(picker, COLUMNS, ROWS);
    lv_obj_set_style_pad_gap(picker, LV_DPX(2), LV_PART_MAIN);
    lv_obj_set_scrollable(picker, false);
    lvgl_grid_navigation_add(picker);

    for (uint32_t part = 0; part < 2; ++part) {
        const uint32_t index = firstValue + part;
        const auto column = static_cast<int32_t>(part * 2);
        createTimeButton(picker, LVGL_ICON_SHARED_KEYBOARD_ARROW_UP, column, 0, index * 2 + 1, context);
        context->eventForm.timeValues[index] = createTimeValue(picker, column);
        createTimeButton(picker, LVGL_ICON_SHARED_KEYBOARD_ARROW_DOWN, column, 2, index * 2, context);
    }
    lv_obj_t* colon = lv_label_create(picker);
    lv_label_set_text(colon, ":");
    lv_obj_set_grid_cell(colon, LV_GRID_ALIGN_CENTER, 1, 1, LV_GRID_ALIGN_CENTER, 1, 1);
}

void onEventIntervalChanged(lv_event_t* event) {
    auto* context = contextOf(event);
    if (context->eventForm.loading || refuseEditWhileUploading(context)) return;
    context->eventDraft.interval = lvgl_sliderbox_get_value(context->eventForm.intervalBox);
}

void onEventCountChanged(lv_event_t* event) {
    auto* context = contextOf(event);
    if (context->eventForm.loading || refuseEditWhileUploading(context)) return;
    context->eventDraft.count = lvgl_sliderbox_get_value(context->eventForm.countBox);
}

void onPickerDayClicked(lv_event_t* event);

// Fills the calendar of the event form, while it is shown.
void refreshDatePicker(CalendarContext* context) {
    CalendarEventForm& form = context->eventForm;
    if (form.picker == nullptr || !context->eventFormVisible || context->dateTarget == CalendarDateTarget::None) return;
    lv_label_set_text(form.pickerTitle, calendarMonthLabel(context->pickerYear, context->pickerMonth).c_str());
    std::vector<CalendarEvent> monthEvents;
    if (const auto* events = knownEvents(context)) {
        calendarExpandEventsForMonth(*events, context->pickerYear, context->pickerMonth, monthEvents);
    }
    const CalendarEventDraft& draft = context->eventDraft;
    const CalendarDate& picked = context->dateTarget == CalendarDateTarget::Until ? draft.until : draft.date;
    monthGridFill(form.pickerGrid, context->pickerYear, context->pickerMonth, monthEvents, picked,
                  context->shownToday, onPickerDayClicked, context);
}

void changePickerMonth(CalendarContext* context, int offset) {
    const CalendarDate target = calendarAddMonths({context->pickerYear, context->pickerMonth, 1}, offset);
    if (target.year < 1000 || target.year > 9999) return;
    context->pickerYear = target.year;
    context->pickerMonth = target.month;
    refreshDatePicker(context);
}

void openDatePicker(CalendarContext* context, CalendarDateTarget target) {
    if (context->eventUploading) return;
    const CalendarDate& date =
        target == CalendarDateTarget::Until ? context->eventDraft.until : context->eventDraft.date;
    context->dateTarget = target;
    context->pickerYear = date.year;
    context->pickerMonth = date.month;
    refreshVisibility(context);
    lv_group_focus_obj(context->eventForm.pickerGrid.days);
    monthGridFocusSelected(context->eventForm.pickerGrid, date);
}

// Back to the form, with the focus on the button that opened the calendar.
void closeDatePicker(CalendarContext* context) {
    const CalendarEventForm& form = context->eventForm;
    lv_obj_t* row = context->dateTarget == CalendarDateTarget::Until ? form.untilRow : form.dateRow;
    context->dateTarget = CalendarDateTarget::None;
    refreshVisibility(context);
    lvgl_grid_navigation_focus_without_touch(row, lv_obj_get_child(row, 0));
}

void onPickerDayClicked(lv_event_t* event) {
    auto* context = contextOf(event);
    CalendarEventDraft& draft = context->eventDraft;
    const CalendarDate date = dayButtonDate(lv_event_get_current_target_obj(event));
    if (context->dateTarget == CalendarDateTarget::Until) draft.until = date;
    else calendarMoveDraftDate(draft, date);
    closeDatePicker(context);
}

void onPickerPreviousMonth(lv_event_t* event) {
    changePickerMonth(contextOf(event), -1);
}

void onPickerNextMonth(lv_event_t* event) {
    changePickerMonth(contextOf(event), 1);
}

void onEventDatePressed(lv_event_t* event) {
    openDatePicker(contextOf(event), CalendarDateTarget::Start);
}

void onEventUntilPressed(lv_event_t* event) {
    openDatePicker(contextOf(event), CalendarDateTarget::Until);
}

// A button that shows a date and opens the calendar for it. Returns its label.
lv_obj_t* createDateButton(lv_obj_t* row, lv_event_cb_t callback, CalendarContext* context) {
    lv_obj_t* button = lv_button_create(row);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, context);
    return lv_label_create(button);
}

void onEventRepeatPressed(lv_event_t* event) {
    auto* context = contextOf(event);
    if (refuseEditWhileUploading(context)) return;
    CalendarEventDraft& draft = context->eventDraft;
    draft.repeat = static_cast<CalendarRepeat>(eventChipIndex(event));
    if (draft.repeat == CalendarRepeat::Weekly) {
        draft.weekdays |= static_cast<uint8_t>(1U << calendarWeekday(draft.date));
    }
    refreshEventForm(context);
}

void onEventWeekdayPressed(lv_event_t* event) {
    auto* context = contextOf(event);
    if (refuseEditWhileUploading(context)) return;
    CalendarEventDraft& draft = context->eventDraft;
    // The start always occurs, so its weekday stays selected.
    draft.weekdays = static_cast<uint8_t>((draft.weekdays ^ (1U << eventChipIndex(event))) |
                                          (1U << calendarWeekday(draft.date)));
    refreshEventForm(context);
}

void onEventEndPressed(lv_event_t* event) {
    auto* context = contextOf(event);
    if (refuseEditWhileUploading(context)) return;
    context->eventDraft.repeatEnd = static_cast<CalendarRepeatEnd>(eventChipIndex(event));
    refreshEventForm(context);
}

void onEventScopePressed(lv_event_t* event) {
    auto* context = contextOf(event);
    if (refuseEditWhileUploading(context)) return;
    context->eventDraft.scope = static_cast<CalendarEventScope>(eventChipIndex(event));
    refreshEventForm(context);
}

void onEventSave(lv_event_t* event) {
    auto* context = contextOf(event);
    if (context->eventUploading) return;
    if (const char* problem = eventDraftProblem(context->eventDraft, context->originalEvent)) {
        setEventFormStatus(context, problem);
        return;
    }
    if (time(nullptr) < CLOCK_VALID_AFTER) {
        setEventFormStatus(context, tr("Set the device clock to save events."));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(context->settingsMutex);
        context->pendingEvent = context->eventDraft;
        context->pendingEventGeneration = context->settingsGeneration.load();
    }
    context->eventUploading = true;
    setEventFormStatus(context, tr("Uploading event..."));
    refreshEventForm(context);
    signalRequest(context, REQUEST_SAVE_EVENT);
}

void onEventCancel(lv_event_t* event) {
    closeEventForm(contextOf(event));
}

void openEventForm(CalendarContext* context) {
    const CalendarDate date = selectedDate(context);
    context->eventDraft = CalendarEventDraft {};
    context->eventDraft.date = date;
    context->eventDraft.weekdays = static_cast<uint8_t>(1U << calendarWeekday(date));
    context->eventDraft.until = calendarAddDays(date, 30);
    context->originalEvent = context->eventDraft;
    context->settingsVisible = false;
    context->eventFormVisible = true;
    context->dateTarget = CalendarDateTarget::None;
    // A message about another event doesn't belong to the new one.
    setStatusLocked(context, "", false);
    setEventFormStatus(context, "");
    loadEventForm(context);
    refreshAll(context);
    lv_group_focus_obj(context->eventForm.titleInput);
}

void onDiscardTimer(lv_timer_t* timer) {
    auto* context = static_cast<CalendarContext*>(lv_timer_get_user_data(timer));
    context->discardTimer = nullptr;
    if (context->eventFormVisible && !context->eventUploading) closeEventForm(context);
}

// Runs on the dialog's task. Its stack is too small to refresh the calendar, so the LVGL task closes the form.
void onDiscardDialogResult(int32_t button, void* userData) {
    if (button != 1) return;
    auto* context = static_cast<CalendarContext*>(userData);
    lvgl_lock();
    if (context->eventForm.panel != nullptr && context->discardTimer == nullptr) {
        context->discardTimer = lv_timer_create(onDiscardTimer, 1, context);
        if (context->discardTimer != nullptr) lv_timer_set_repeat_count(context->discardTimer, 1);
    }
    lvgl_unlock();
}

void closeEventFormOrWarn(CalendarContext* context) {
    if (context->eventUploading || sameEventInput(context->eventDraft, context->originalEvent)) {
        closeEventForm(context);
        return;
    }
    const char* const buttons[] = {tr("No"), tr("Yes")};
    window_manager_alert_dialog(context->appInstanceId, tr("Unsaved changes"),
                                tr("Are you sure you want to discard your changes?"), buttons, 2,
                                onDiscardDialogResult, context);
}

void closeEventForm(CalendarContext* context) {
    context->eventFormVisible = false;
    refreshAll(context);
    focusContent(context);
}

void onEventRowClicked(lv_event_t* event) {
    auto* context = contextOf(event);
    if (context->eventUploading || context->eventLoading) return;
    const size_t index = eventListRowIndex(static_cast<lv_obj_t*>(lv_event_get_current_target(event)));
    if (index >= context->eventRefs.size()) return;
    const CalendarEventRef& ref = context->eventRefs[index];
    if (ref.uid[0] == '\0') {
        setStatusLocked(context, tr("This event can't be edited here."), true);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(context->settingsMutex);
        context->pickedEvent = ref;
    }
    context->eventLoading = true;
    setStatusLocked(context, tr("Loading event..."), false);
    refreshToolbar(context);
    signalRequest(context, REQUEST_LOAD_EVENT);
}

void onAddEvent(lv_event_t* event) {
    openEventForm(contextOf(event));
}

void onPreviousOrAdd(lv_event_t* event) {
    const auto* context = contextOf(event);
    if (!context->splitLayout && context->page == CalendarPage::Agenda) {
        onAddEvent(event);
    } else {
        onPreviousMonth(event);
    }
}

void createEventForm(CalendarContext* context, lv_obj_t* parent) {
    CalendarEventForm& form = context->eventForm;
    form.panel = lv_obj_create(parent);
    lv_obj_set_width(form.panel, LV_PCT(100));
    lv_obj_set_flex_grow(form.panel, 1);
    lv_obj_set_flex_flow(form.panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(form.panel, LV_DPX(8), 0);
    lv_obj_set_style_pad_gap(form.panel, LV_DPX(6), 0);
    lv_obj_set_style_border_width(form.panel, 0, LV_PART_MAIN);
    lv_obj_set_scroll_dir(form.panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(form.panel, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_hidden(form.panel, !context->eventFormVisible);

    createFormLabel(form.panel, tr("Title"));
    form.titleInput = lv_textarea_create(form.panel);
    lv_textarea_set_one_line(form.titleInput, true);
    lv_textarea_set_max_length(form.titleInput, sizeof(context->eventDraft.title) - 1);
    lv_textarea_set_placeholder_text(form.titleInput, tr("Event title"));
    lv_obj_set_width(form.titleInput, LV_PCT(100));
    lv_obj_add_event_cb(form.titleInput, onEventTitleChanged, LV_EVENT_VALUE_CHANGED, context);
    lv_obj_add_event_cb(form.titleInput, onEventTitleReady, LV_EVENT_READY, context);

    form.dateRow = createEventRow(form.panel);
    form.dateLabel = createDateButton(form.dateRow, onEventDatePressed, context);
    form.spanLabel = createFormLabel(form.panel, "");
    form.zoneLabel = createFormLabel(form.panel, "");

    lv_obj_t* allDayRow = createEventRow(form.panel);
    lv_label_set_text(lv_label_create(allDayRow), tr("All day"));
    form.allDaySwitch = lv_switch_create(allDayRow);
    lv_obj_add_event_cb(form.allDaySwitch, onEventAllDayChanged, LV_EVENT_VALUE_CHANGED, context);

    // Side by side. A very narrow screen puts one below the other.
    form.timeBox = createEventBox(form.panel, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(form.timeBox, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    createTimePicker(context, form.timeBox, tr("Start"), 0);
    createTimePicker(context, form.timeBox, tr("End"), 2);

    form.scopeBox = createEventBox(form.panel, LV_FLEX_FLOW_COLUMN);
    createFormLabel(form.scopeBox, tr("Apply to"));
    lv_obj_t* scopeRow = createEventRow(form.scopeBox);
    const char* const scopeNames[2] = {tr("This event"), tr("All events")};
    for (uint32_t i = 0; i < 2; ++i) {
        form.scopeChips[i] = createEventChip(scopeRow, scopeNames[i], i, onEventScopePressed, context);
    }

    form.repeatBox = createEventBox(form.panel, LV_FLEX_FLOW_COLUMN);
    createFormLabel(form.repeatBox, tr("Repeat"));
    lv_obj_t* repeatRow = createEventRow(form.repeatBox);
    const char* const repeatNames[5] = {tr("None"), tr("Daily"), tr("Weekly"), tr("Monthly"), tr("Yearly")};
    for (uint32_t i = 0; i < 5; ++i) {
        form.repeatChips[i] = createEventChip(repeatRow, repeatNames[i], i, onEventRepeatPressed, context);
    }
    form.customChip = createEventChip(repeatRow, tr("Custom"), static_cast<uint32_t>(CalendarRepeat::Custom),
                                      onEventRepeatPressed, context);
    form.intervalRow = createEventBox(form.repeatBox, LV_FLEX_FLOW_COLUMN);
    form.intervalBox = createEventSlider(form.intervalRow, tr("Repeat every"), 1, 99, 1, onEventIntervalChanged, context);

    form.weekdayRow = createEventRow(form.repeatBox);
    for (uint32_t i = 0; i < 7; ++i) {
        form.weekdayChips[i] = createEventChip(form.weekdayRow, calendarWeekdayName(static_cast<int>(i)), i,
                                               onEventWeekdayPressed, context);
    }

    form.endRow = createEventBox(form.repeatBox, LV_FLEX_FLOW_COLUMN);
    createFormLabel(form.endRow, tr("Ends"));
    lv_obj_t* endChipRow = createEventRow(form.endRow);
    const char* const endNames[3] = {tr("Never"), tr("After"), tr("On date")};
    for (uint32_t i = 0; i < 3; ++i) {
        form.endChips[i] = createEventChip(endChipRow, endNames[i], i, onEventEndPressed, context);
    }
    form.countRow = createEventBox(form.endRow, LV_FLEX_FLOW_COLUMN);
    form.countBox = createEventSlider(form.countRow, tr("Occurrences"), 1, 99, 1, onEventCountChanged, context);
    form.untilRow = createEventRow(form.endRow);
    form.untilLabel = createDateButton(form.untilRow, onEventUntilPressed, context);

    form.status = createFormLabel(form.panel, "");
    lv_obj_set_hidden(form.status, true);

    lv_obj_t* buttons = createEventRow(form.panel);
    form.saveButton = lv_button_create(buttons);
    lv_obj_add_event_cb(form.saveButton, onEventSave, LV_EVENT_CLICKED, context);
    lv_label_set_text(lv_label_create(form.saveButton), tr("Save"));
    createButton(buttons, tr("Cancel"), onEventCancel, context);

    form.picker = lv_obj_create(parent);
    lv_obj_set_width(form.picker, LV_PCT(100));
    lv_obj_set_flex_grow(form.picker, 1);
    lv_obj_set_flex_flow(form.picker, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(form.picker, LV_DPX(4), 0);
    lv_obj_set_style_pad_gap(form.picker, LV_DPX(4), 0);
    lv_obj_set_style_border_width(form.picker, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(form.picker, false);
    lv_obj_set_hidden(form.picker, true);
    lv_obj_t* monthRow = createEventRow(form.picker);
    createIconButton(monthRow, LVGL_ICON_SHARED_KEYBOARD_ARROW_LEFT, onPickerPreviousMonth, context);
    form.pickerTitle = lv_label_create(monthRow);
    lv_obj_set_flex_grow(form.pickerTitle, 1);
    lv_obj_set_style_text_align(form.pickerTitle, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    createIconButton(monthRow, LVGL_ICON_SHARED_KEYBOARD_ARROW_RIGHT, onPickerNextMonth, context);
    form.pickerGrid = monthGridCreate(form.picker);
    lv_obj_set_width(form.pickerGrid.panel, LV_PCT(100));
    lv_obj_set_flex_grow(form.pickerGrid.panel, 1);

    loadEventForm(context);
    if (context->eventUploading) setEventFormStatus(context, tr("Uploading event..."));
}

// The list from today: from the full calendar, or else from the cached upcoming report.
void addUpcomingEvents(CalendarContext* context) {
    const bool covered =
        context->upcomingEventsGeneration == context->settingsGeneration.load() &&
        calendarUpcomingWindowCoversNow(context->upcomingWindowStart,
                                        context->upcomingWindowEnd);
    context->agendaUsesLocalCalendar = hasFullCalendar(context);
    context->agendaCoverageExpired = !covered;
    context->agendaWindowStart = 0;
    context->agendaNextRefresh = 0;
    std::vector<CalendarEvent> localEvents;
    const std::vector<CalendarEvent>* shownEvents = &context->upcomingEvents;
    if (context->agendaUsesLocalCalendar) {
        const int64_t now = static_cast<int64_t>(time(nullptr));
        if (now < 1735689600) {
            eventListAddMessage(context->agendaPanel, tr("Set the device clock to view the Agenda."));
            return;
        }
        context->agendaWindowStart = now;
        const bool expandedComplete = calendarExpandEventsForInterval(
            context->events, now, now + 30 * 24 * 60 * 60, localEvents,
            &context->agendaNextRefresh);
        const bool complete = context->fullCalendarHasTiming && expandedComplete;
        if (!complete && covered) {
            context->agendaUsesLocalCalendar = false;
        } else if (!complete) {
            eventListAddMessage(context->agendaPanel,
                tr("Some cached events cannot be calculated. Sync may be needed."));
        }
        if (context->agendaUsesLocalCalendar) shownEvents = &localEvents;
    } else if (!covered) {
        eventListAddMessage(context->agendaPanel,
            tr("Cached Agenda does not cover the current 30-day window. Sync to refresh."));
        return;
    }

    if (shownEvents->empty()) {
        eventListAddMessage(context->agendaPanel, tr("No events found in the next 30 days."));
        return;
    }
    eventListAddEvents(context->agendaPanel, *shownEvents, context->shownToday, context->shownToday,
                       context->eventRefs, onEventRowClicked, context);
}

// The list from a picked day.
void addEventsFrom(CalendarContext* context, const CalendarDate& date) {
    const std::vector<CalendarEvent>* source = knownEvents(context);
    // The upcoming report only has the days of its window.
    CalendarDate syncedUntil {};
    if (source != nullptr && !hasFullCalendar(context)) {
        CalendarDate first {};
        char key[11] {};
        char firstKey[11] {};
        char lastKey[11] {};
        calendarDateKey(date, key);
        if (sscanf(context->upcomingWindowStart, "%4d%2d%2d", &first.year, &first.month, &first.day) != 3 ||
            sscanf(context->upcomingWindowEnd, "%4d%2d%2d", &syncedUntil.year, &syncedUntil.month,
                   &syncedUntil.day) != 3) {
            source = nullptr;
        } else {
            calendarDateKey(first, firstKey);
            calendarDateKey(syncedUntil, lastKey);
            if (strcmp(key, firstKey) < 0 || strcmp(key, lastKey) > 0) source = nullptr;
        }
    }
    if (source == nullptr) {
        eventListAddMessage(context->agendaPanel, tr("Sync to view other dates."));
        return;
    }
    char start[11] {};
    char end[11] {};
    calendarDateKey(date, start);
    calendarDateKey(calendarAddDays(date, 30), end);
    std::vector<CalendarEvent> events;
    const bool complete = calendarExpandEventsForDateRange(*source, start, end, events);
    if (!complete) {
        eventListAddMessage(context->agendaPanel, tr("Some recurring events could not be expanded."));
    }
    if (!events.empty()) {
        eventListAddEvents(context->agendaPanel, events, date, context->shownToday,
                           context->eventRefs, onEventRowClicked, context);
    } else if (hasFullCalendar(context)) {
        eventListAddMessage(context->agendaPanel, tr("No events in the 30 days from this date."));
    }
    if (!hasFullCalendar(context)) {
        std::string message = tr("Events are synced up to {date}.");
        const size_t position = message.find("{date}");
        if (position != std::string::npos) {
            message.replace(position, 6, calendarDayLabel(syncedUntil, context->shownToday));
        }
        eventListAddMessage(context->agendaPanel, message.c_str());
    }
}

void refreshEventList(CalendarContext* context) {
    if (context->agendaPanel == nullptr) return;
    lv_obj_clean(context->agendaPanel);
    context->eventRefs.clear();
    // Without the full calendar, the upcoming report is all there is for today.
    if (context->followToday ||
        (context->selectedDate == context->shownToday && !hasFullCalendar(context))) {
        addUpcomingEvents(context);
    } else {
        addEventsFrom(context, context->selectedDate);
    }
}

void onAgendaCoverageTimer(lv_timer_t* timer) {
    auto* context = static_cast<CalendarContext*>(lv_timer_get_user_data(timer));
    if (context->agendaPanel == nullptr) return;
    if (updateToday(context)) {
        refreshAll(context);
        return;
    }
    if (!listVisible(context) || !context->followToday) return;

    const int64_t now = static_cast<int64_t>(time(nullptr));
    if (context->agendaUsesLocalCalendar) {
        if ((context->agendaWindowStart == 0 && now >= 1735689600) ||
            (context->agendaWindowStart != 0 &&
             (now < context->agendaWindowStart || now >= context->agendaNextRefresh))) {
            const int32_t scrollY = lv_obj_get_scroll_y(context->agendaPanel);
            refreshEventList(context);
            lv_obj_update_layout(context->agendaPanel);
            lv_obj_scroll_to_y(context->agendaPanel, scrollY, LV_ANIM_OFF);
        }
        return;
    }
    const bool covered = context->upcomingEventsGeneration == context->settingsGeneration.load() &&
        calendarUpcomingWindowCoversNow(context->upcomingWindowStart, context->upcomingWindowEnd);
    if (covered == context->agendaCoverageExpired) {
        refreshEventList(context);
    }
}

void onStatusTimeout(lv_timer_t* timer) {
    auto* context = static_cast<CalendarContext*>(lv_timer_get_user_data(timer));
    if (context->statusTimer != timer) return;
    context->statusTimer = nullptr;
    context->statusShouldExpire = false;
    context->status[0] = '\0';
    if (context->statusLabel != nullptr) {
        lv_label_set_text(context->statusLabel, "");
        lv_obj_add_flag(context->statusLabel, LV_OBJ_FLAG_HIDDEN);
    }
}

void scheduleStatusTimeout(CalendarContext* context) {
    if (context->statusLabel == nullptr || context->status[0] == '\0') return;
    if (context->statusTimer != nullptr) {
        lv_timer_delete(context->statusTimer);
        context->statusTimer = nullptr;
    }
    context->statusTimer = lv_timer_create(onStatusTimeout, 5000, context);
    if (context->statusTimer != nullptr) {
        lv_timer_set_repeat_count(context->statusTimer, 1);
    }
}

void setStatusLocked(CalendarContext* context, const char* status, bool dismissAfterTimeout) {
    if (context->statusTimer != nullptr) {
        lv_timer_delete(context->statusTimer);
        context->statusTimer = nullptr;
    }
    copyText(context->status, sizeof(context->status), status);
    context->statusShouldExpire = dismissAfterTimeout;
    if (context->statusLabel != nullptr) {
        lv_label_set_text(context->statusLabel, context->status);
        if (context->status[0] == '\0') {
            lv_obj_add_flag(context->statusLabel, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(context->statusLabel, LV_OBJ_FLAG_HIDDEN);
        }
        if (dismissAfterTimeout) scheduleStatusTimeout(context);
    }
}

void setStatus(CalendarContext* context, const char* status) {
    lvgl_lock();
    setStatusLocked(context, status, false);
    lvgl_unlock();
}

void setTransientStatus(CalendarContext* context, const char* status) {
    lvgl_lock();
    setStatusLocked(context, status, true);
    lvgl_unlock();
}

void setStatusForGeneration(CalendarContext* context, uint32_t generation,
                            const char* status) {
    lvgl_lock();
    const char* message = context->settingsGeneration.load() == generation
        ? status
        : tr("Sync discarded because calendar settings changed.");
    setStatusLocked(context, message, true);
    lvgl_unlock();
}

bool updateCalendarData(CalendarContext* context, uint32_t expectedGeneration,
                        bool updateFullCalendar, std::vector<CalendarEvent>&& events,
                        bool updateUpcoming, std::vector<CalendarEvent>&& upcomingEvents,
                        const char* upcomingWindowStart, const char* upcomingWindowEnd,
                        std::vector<CalendarEvent>& cachedEvents,
                        std::vector<CalendarEvent>& cachedUpcomingEvents,
                        char cachedWindowStart[17], char cachedWindowEnd[17],
                        bool& cachedFullCalendarAvailable,
                        bool& cachedFullCalendarHasTiming) {
    if (context->settingsGeneration.load() != expectedGeneration) return false;
    lvgl_lock();
    if (context->settingsGeneration.load() != expectedGeneration) {
        lvgl_unlock();
        return false;
    }
    if (updateFullCalendar) {
        context->events = std::move(events);
        context->fullCalendarAvailable = true;
        context->fullCalendarHasTiming = true;
        context->fullCalendarGeneration = expectedGeneration;
        refreshMonth(context);
        refreshWeekStrip(context);
    }
    if (updateUpcoming) {
        context->upcomingEvents = std::move(upcomingEvents);
        context->upcomingEventsGeneration = expectedGeneration;
        copyText(context->upcomingWindowStart, sizeof(context->upcomingWindowStart),
                 upcomingWindowStart);
        copyText(context->upcomingWindowEnd, sizeof(context->upcomingWindowEnd),
                 upcomingWindowEnd);
        refreshMonth(context);
        refreshWeekStrip(context);
        refreshEventList(context);
    }
    if (updateFullCalendar && !updateUpcoming) refreshEventList(context);
    cachedEvents = context->events;
    cachedUpcomingEvents = context->upcomingEvents;
    copyText(cachedWindowStart, 17, context->upcomingWindowStart);
    copyText(cachedWindowEnd, 17, context->upcomingWindowEnd);
    cachedFullCalendarAvailable = context->fullCalendarAvailable;
    cachedFullCalendarHasTiming = context->fullCalendarHasTiming;
    lvgl_unlock();
    return true;
}

void saveSettings(CalendarContext* context) {
    const CalendarSyncSettings settings = getCalendarSyncSettings(context);
    char path[256];
    if (!getSettingsPath(path, sizeof(path))) {
        setStatus(context, tr("Could not locate app storage; settings were not saved."));
        return;
    }
    Preferences* preferences = preferences_open(path);
    if (preferences == nullptr) {
        setStatus(context, tr("Could not open app storage; settings were not saved."));
        return;
    }
    preferences_put_string(preferences, "cacheIdentity", settings.cacheIdentity);
    preferences_put_string(preferences, "calendarUrl", settings.calendarUrl);
    preferences_put_string(preferences, "username", settings.username);
    preferences_put_string(preferences, "password", settings.password);
    preferences_close(preferences);
    setStatus(context, tr("Calendar settings saved."));
}

// Fetches the event of the tapped row and opens the form with what the server has.
void loadCalendarEvent(CalendarContext* context) {
    CalendarEventRef picked;
    {
        std::lock_guard<std::mutex> lock(context->settingsMutex);
        picked = context->pickedEvent;
    }
    uint32_t generation = 0;
    const CalendarSyncSettings settings = getCalendarSyncSettings(context, &generation);
    char message[sizeof(context->status)] {};
    CalendarEventDraft draft {};
    std::string reply;
    bool loaded = calendarFetchEvent(settings, picked.uid, context->editObject, reply, message, sizeof(message));
    char localId[sizeof(picked.localId)] {};
    copyText(localId, sizeof(localId), picked.localId);
    if (loaded) {
        std::vector<CalendarEvent> events;
        calendarParseResponse(reply, events);
        const bool series = std::any_of(events.begin(), events.end(), [&picked](const CalendarEvent& event) {
            return strcmp(event.uid, picked.uid) == 0 &&
                   (event.recurrenceRule[0] != '\0' || event.recurrenceOverride);
        });
        // A rule that changed since the sync may no longer have the occurrence that was tapped.
        if (series) {
            events.erase(std::remove_if(events.begin(), events.end(), [&picked](const CalendarEvent& event) {
                return strcmp(event.uid, picked.uid) != 0;
            }), events.end());
            loaded = calendarFindOccurrence(events, picked.startDate, picked.localId, picked.startTime, localId);
            if (!loaded) {
                copyText(message, sizeof(message), tr("The event changed on the server. Sync and try again."));
            }
        }
    }
    if (loaded) {
        const CalendarEditResult result =
            calendarReadEventDraft(context->editObject.ics, picked.uid, localId, draft);
        if (result == CalendarEditResult::NotFound) {
            copyText(message, sizeof(message), tr("The event changed on the server. Sync and try again."));
        } else if (result != CalendarEditResult::Ok) {
            copyText(message, sizeof(message), tr("This event can't be edited here."));
        }
        loaded = result == CalendarEditResult::Ok;
    }
    if (loaded) {
        copyText(context->editUid, sizeof(context->editUid), picked.uid);
        copyText(context->editLocalId, sizeof(context->editLocalId), localId);
    }

    lvgl_lock();
    context->eventLoading = false;
    if (context->settingsGeneration.load() != generation) {
        loaded = false;
        copyText(message, sizeof(message), tr("Calendar changed. Sync to load its events."));
    }
    // The user may have gone to another page while the event was loading.
    if (loaded && !context->settingsVisible && !context->eventFormVisible && context->window != 0) {
        context->originalEvent = draft;
        context->eventDraft = draft;
        context->eventFormVisible = true;
        context->dateTarget = CalendarDateTarget::None;
        setStatusLocked(context, "", false);
        if (context->eventForm.panel != nullptr) {
            setEventFormStatus(context, "");
            loadEventForm(context);
            refreshAll(context);
            lv_group_focus_obj(context->eventForm.titleInput);
        }
    } else {
        setStatusLocked(context, message, true);
        refreshAll(context);
    }
    lvgl_unlock();
}

// Uploads the draft as a new event, or as a change of the loaded one.
void saveCalendarEvent(CalendarContext* context) {
    CalendarEventDraft draft {};
    CalendarEventDraft original {};
    uint32_t draftGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(context->settingsMutex);
        draft = context->pendingEvent;
        original = context->originalEvent;
        draftGeneration = context->pendingEventGeneration;
    }
    char message[sizeof(context->status)] {};
    bool saved = false;
    bool changed = true;
    uint32_t settingsGeneration = 0;
    const CalendarSyncSettings settings = getCalendarSyncSettings(context, &settingsGeneration);
    const time_t now = time(nullptr);
    char stamp[17] {};
    tm utc {};
    gmtime_r(&now, &utc);
    strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", &utc);
    std::string ics;

    if (settingsGeneration != draftGeneration) {
        copyText(message, sizeof(message), tr("Event not uploaded: calendar settings changed."));
    } else if (draft.editing) {
        const CalendarEditResult result = calendarPatchEventIcs(context->editObject.ics, context->editUid,
                                                                context->editLocalId, original, draft, stamp, ics);
        if (result == CalendarEditResult::Ok) {
            changed = ics != context->editObject.ics;
            saved = !changed || calendarUpdateEvent(settings, context->editObject, ics, message, sizeof(message));
        } else if (result == CalendarEditResult::SeriesCannotMove) {
            copyText(message, sizeof(message),
                     tr("This series has changed occurrences. Move a single event instead."));
        } else if (result == CalendarEditResult::SeriesRuleLocked) {
            copyText(message, sizeof(message),
                     tr("This series has changed or deleted occurrences, so its repeat settings can't be changed."));
        } else if (result == CalendarEditResult::SeriesMoveUnsupported) {
            copyText(message, sizeof(message),
                     tr("This series can't be moved to that date. Move a single event instead."));
        } else if (result == CalendarEditResult::ZoneUnsupported) {
            copyText(message, sizeof(message),
                     tr("The time zone of this event isn't supported, so this change can't be saved."));
        } else if (result == CalendarEditResult::EndBeforeStart) {
            copyText(message, sizeof(message), tr("The end must be after the start."));
        } else if (result == CalendarEditResult::UntilBeforeStart) {
            copyText(message, sizeof(message), tr("The end date must not be before the start."));
        } else {
            copyText(message, sizeof(message), tr("The event could not be saved."));
        }
    } else {
        // The same draft is sent again under the same ID, as the server may have stored the last attempt.
        char uid[40] {};
        bool resend = false;
        if (context->sentUid[0] != '\0' && calendarBuildEventIcs(draft, context->sentUid, context->sentStamp, ics) &&
            ics == context->sentIcs) {
            copyText(uid, sizeof(uid), context->sentUid);
            resend = true;
        } else {
            snprintf(uid, sizeof(uid), "%08x%08x@tactility",
                     static_cast<unsigned>(esp_random()), static_cast<unsigned>(esp_random()));
        }
        if (resend || calendarBuildEventIcs(draft, uid, stamp, ics)) {
            if (!resend) {
                copyText(context->sentUid, sizeof(context->sentUid), uid);
                copyText(context->sentStamp, sizeof(context->sentStamp), stamp);
                context->sentIcs = ics;
            }
            bool exists = false;
            saved = calendarCreateEvent(settings, uid, ics, message, sizeof(message), &exists) || (resend && exists);
            if (saved) {
                context->sentUid[0] = '\0';
                context->sentIcs.clear();
            }
        } else {
            copyText(message, sizeof(message), tr("The event could not be saved."));
        }
    }

    lvgl_lock();
    context->eventUploading = false;
    const bool formOpen = context->eventFormVisible;
    if (saved && formOpen) {
        closeEventForm(context);
    } else if (formOpen) {
        setEventFormStatus(context, message);
        refreshEventForm(context);
        // A buried window has no form to show the message in.
        if (context->eventForm.panel == nullptr) setStatusLocked(context, message, true);
    } else {
        refreshAll(context);
    }
    lvgl_unlock();

    if (saved) {
        if (changed) signalRequest(context, REQUEST_SYNC);
    } else if (!formOpen) {
        setTransientStatus(context, message);
    }
}
} // namespace

void calendarLoadSettings(CalendarContext* context) {
    char path[256];
    if (!getSettingsPath(path, sizeof(path))) {
        copyText(context->status, sizeof(context->status), tr("App storage is unavailable; settings cannot be saved."));
        return;
    }
    Preferences* preferences = preferences_open(path);
    if (preferences == nullptr) {
        copyText(context->status, sizeof(context->status), tr("Could not read calendar settings."));
        return;
    }
    const error_t urlResult = preferences_opt_string(preferences, "calendarUrl", context->calendarUrl, sizeof(context->calendarUrl));
    const error_t usernameResult = preferences_opt_string(preferences, "username", context->username, sizeof(context->username));
    const error_t passwordResult = preferences_opt_string(preferences, "password", context->password, sizeof(context->password));
    const error_t identityResult = preferences_opt_string(preferences, "cacheIdentity",
        context->cacheIdentity, sizeof(context->cacheIdentity));
    if (identityResult == ERROR_NOT_FOUND ||
        (identityResult == ERROR_NONE && context->cacheIdentity[0] == '\0')) {
        createCacheIdentity(context->cacheIdentity, sizeof(context->cacheIdentity));
        preferences_put_string(preferences, "cacheIdentity", context->cacheIdentity);
    }
    preferences_close(preferences);
    if ((urlResult != ERROR_NONE && urlResult != ERROR_NOT_FOUND) ||
        (usernameResult != ERROR_NONE && usernameResult != ERROR_NOT_FOUND) ||
        (passwordResult != ERROR_NONE && passwordResult != ERROR_NOT_FOUND) ||
        (identityResult != ERROR_NONE && identityResult != ERROR_NOT_FOUND)) {
        copyText(context->status, sizeof(context->status), tr("Calendar settings could not be loaded completely."));
        return;
    }
    if (context->calendarUrl[0] != '\0') {
        copyText(context->status, sizeof(context->status), tr("Ready to sync the full calendar."));
    }
}

void calendarLoadCachedEvents(CalendarContext* context) {
    uint32_t cacheGeneration = 0;
    const CalendarSyncSettings settings = getCalendarSyncSettings(context, &cacheGeneration);
    if (settings.calendarUrl[0] == '\0') return;

    std::vector<CalendarEvent> events;
    std::vector<CalendarEvent> upcomingEvents;
    bool found = false;
    bool matchesSettings = false;
    bool fullCalendarAvailable = false;
    bool fullCalendarHasTiming = false;
    if (!calendarLoadCache(settings, events, upcomingEvents, fullCalendarAvailable,
                           fullCalendarHasTiming,
                           context->upcomingWindowStart,
                           sizeof(context->upcomingWindowStart),
                           context->upcomingWindowEnd,
                           sizeof(context->upcomingWindowEnd),
                           found, matchesSettings)) {
        copyText(context->status, sizeof(context->status), tr("Saved calendar cache is invalid; sync to refresh."));
        return;
    }
    if (!found || !matchesSettings) return;

    context->events = std::move(events);
    context->upcomingEvents = std::move(upcomingEvents);
    context->fullCalendarAvailable = fullCalendarAvailable;
    context->fullCalendarHasTiming = fullCalendarHasTiming;
    context->fullCalendarGeneration = cacheGeneration;
    context->upcomingEventsGeneration = cacheGeneration;
    if (context->fullCalendarAvailable ||
        calendarUpcomingWindowCoversNow(context->upcomingWindowStart,
                                        context->upcomingWindowEnd)) {
        snprintf(context->status, sizeof(context->status),
            tr("Loaded %zu cached events. Sync to update."), context->events.size());
    } else {
        copyText(context->status, sizeof(context->status),
                 tr("Cached Agenda window expired. Sync to refresh."));
    }
    context->statusShouldExpire = true;
}

void calendarCreateWidgets(lv_obj_t* parent, void* userData) {
    auto* context = static_cast<CalendarContext*>(userData);
    const CalendarSyncSettings settingsSnapshot = getCalendarSyncSettings(context);
    updateToday(context);

    const int32_t width = lv_display_get_horizontal_resolution(nullptr);
    const int32_t height = lv_display_get_vertical_resolution(nullptr);
    context->splitLayout = std::max(width, height) >= SPLIT_MIN_LONG_SIDE &&
        std::min(width, height) >= SPLIT_MIN_SHORT_SIDE;
    const bool landscape = width > height;

    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(parent, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(parent, false);
    lv_obj_set_style_border_width(parent, 0, LV_PART_MAIN);

    context->toolbar = window_manager_toolbar_create(parent, context->appInstanceId, tr("Calendar"));
    lv_obj_align(context->toolbar, LV_ALIGN_TOP_MID, 0, 0);
    lvgl_toolbar_set_nav_action(context->toolbar, LV_SYMBOL_CLOSE, onClose, context);
    context->todayButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_CIRCLE, onToday, context);
    context->previousButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_KEYBOARD_ARROW_LEFT, onPreviousOrAdd, context);
    context->nextButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_KEYBOARD_ARROW_RIGHT, onNextMonth, context);
    // A toolbar holds at most TOOLBAR_ACTION_LIMIT (5) actions.
    if (context->splitLayout) {
        context->addEventButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_ADD, onAddEvent, context);
    } else {
        context->viewButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_CALENDAR_MONTH, onToggleView, context);
    }
    context->settingsButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_SETTINGS, onOpenSettings, context);

    context->statusLabel = lv_label_create(parent);
    lv_obj_set_width(context->statusLabel, LV_PCT(100));
    lv_label_set_long_mode(context->statusLabel, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(context->statusLabel, lvgl_get_text_font(FONT_SIZE_SMALL), 0);
    lv_obj_set_style_pad_hor(context->statusLabel, 6, 0);
    lv_label_set_text(context->statusLabel, context->status);
    if (context->status[0] == '\0') {
        lv_obj_add_flag(context->statusLabel, LV_OBJ_FLAG_HIDDEN);
    }
    if (context->statusShouldExpire) scheduleStatusTimeout(context);

    system_bars_set_main_action(LVGL_ICON_SHARED_REFRESH, onSyncMainAction, context);
    system_bars_set_page_button_callbacks(onPreviousPage, onNextPage, context);
    system_bars_set_page_buttons_visible(true);

    context->contentPanel = lv_obj_create(parent);
    lv_obj_remove_style_all(context->contentPanel);
    lv_obj_set_width(context->contentPanel, LV_PCT(100));
    lv_obj_set_flex_grow(context->contentPanel, 1);
    lv_obj_set_flex_flow(context->contentPanel,
        context->splitLayout && landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(context->contentPanel, false);

    if (context->splitLayout) {
        context->monthGrid = monthGridCreate(context->contentPanel);
        context->agendaPanel = eventListCreate(context->contentPanel);
        if (landscape) {
            lv_obj_set_size(context->monthGrid.panel, LV_PCT(55), LV_PCT(100));
            lv_obj_set_height(context->agendaPanel, LV_PCT(100));
        } else {
            lv_obj_set_size(context->monthGrid.panel, LV_PCT(100), LV_PCT(45));
            lv_obj_set_width(context->agendaPanel, LV_PCT(100));
        }
        lv_obj_set_flex_grow(context->agendaPanel, 1);
    } else {
        if (lvgl_indev_exists(LV_INDEV_TYPE_POINTER)) {
            context->weekStrip = weekStripCreate(context->contentPanel, onStripPressed, onStripClicked, context);
        }
        context->agendaPanel = eventListCreate(context->contentPanel);
        lv_obj_set_width(context->agendaPanel, LV_PCT(100));
        lv_obj_set_flex_grow(context->agendaPanel, 1);
        context->monthGrid = monthGridCreate(context->contentPanel);
        lv_obj_set_width(context->monthGrid.panel, LV_PCT(100));
        lv_obj_set_flex_grow(context->monthGrid.panel, 1);
    }

    context->agendaCoverageTimer = lv_timer_create(onAgendaCoverageTimer, 60000, context);
    if (context->agendaCoverageTimer == nullptr) {
        setStatus(context, tr("Could not start the Agenda coverage timer."));
    }

    context->settingsPanel = lv_obj_create(parent);
    lv_obj_set_width(context->settingsPanel, LV_PCT(100));
    lv_obj_set_flex_grow(context->settingsPanel, 1);
    lv_obj_set_flex_flow(context->settingsPanel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(context->settingsPanel, 8, 0);
    lv_obj_set_style_pad_gap(context->settingsPanel, 6, 0);
    lv_obj_set_style_border_width(context->settingsPanel, 0, LV_PART_MAIN);
    lv_obj_set_hidden(context->settingsPanel, true);

    lv_obj_t* hint = lv_label_create(context->settingsPanel);
    lv_label_set_text(hint, tr("Use your CalDAV calendar collection URL."));
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);

    addInput(context->settingsPanel, tr("HTTPS calendar URL"), "https://server/.../calendar/", settingsSnapshot.calendarUrl,
             sizeof(context->calendarUrl) - 1, false, &context->urlInput);
    addInput(context->settingsPanel, tr("Username"), tr("CalDAV username"), settingsSnapshot.username,
             sizeof(context->username) - 1, false, &context->usernameInput);
    addInput(context->settingsPanel, tr("Password"), tr("CalDAV password"), settingsSnapshot.password,
             sizeof(context->password) - 1, true, &context->passwordInput);

    createButton(context->settingsPanel, tr("Save"), onSaveSettings, context);
    createButton(context->settingsPanel, tr("Cancel"), onCancelSettings, context);
    createEventForm(context, parent);
    refreshAll(context);
    if (context->eventFormVisible && context->dateTarget != CalendarDateTarget::None) {
        lv_group_focus_obj(context->eventForm.pickerGrid.days);
    } else if (context->eventFormVisible) {
        lv_group_focus_obj(context->eventForm.titleInput);
    } else if (!context->settingsVisible) {
        focusContent(context);
    }
}

void calendarDestroyWidgets(void* userData) {
    auto* context = static_cast<CalendarContext*>(userData);
    if (context->statusTimer != nullptr) {
        lv_timer_delete(context->statusTimer);
        context->statusTimer = nullptr;
    }
    if (context->agendaCoverageTimer != nullptr) {
        lv_timer_delete(context->agendaCoverageTimer);
        context->agendaCoverageTimer = nullptr;
    }
    if (context->discardTimer != nullptr) {
        lv_timer_delete(context->discardTimer);
        context->discardTimer = nullptr;
    }
    context->agendaCoverageExpired = false;
    system_bars_set_main_action(nullptr, nullptr, nullptr);
    system_bars_set_page_button_callbacks(nullptr, nullptr, nullptr);
    system_bars_set_page_buttons_visible(false);
    context->toolbar = nullptr;
    context->todayButton = nullptr;
    context->previousButton = nullptr;
    context->nextButton = nullptr;
    context->viewButton = nullptr;
    context->contentPanel = nullptr;
    context->agendaPanel = nullptr;
    context->weekStrip = nullptr;
    context->monthGrid = {};
    context->settingsPanel = nullptr;
    context->statusLabel = nullptr;
    context->urlInput = nullptr;
    context->usernameInput = nullptr;
    context->passwordInput = nullptr;
    context->addEventButton = nullptr;
    context->settingsButton = nullptr;
    context->eventForm = {};
    context->eventRefs.clear();
}

void calendarProcessRequests(CalendarContext* context) {
    const uint32_t requests = context->requests.exchange(0);
    if (requests == 0) return;

    if ((requests & REQUEST_SAVE) != 0) {
        saveSettings(context);
    }
    if ((requests & REQUEST_LOAD_EVENT) != 0) {
        loadCalendarEvent(context);
    }
    if ((requests & REQUEST_SAVE_EVENT) != 0) {
        saveCalendarEvent(context);
    }
    if ((requests & REQUEST_SYNC) != 0) {
        setStatus(context, tr("Syncing CalDAV calendar..."));
        uint32_t syncGeneration = 0;
        const CalendarSyncSettings settings = getCalendarSyncSettings(context, &syncGeneration);
        CalendarSyncResult sync;
        const bool anySucceeded = calendarSyncCalendar(settings, sync);
        char message[sizeof(context->status)] {};
        bool cached = true;
        bool agendaClockValid = false;
        bool localAgendaComplete = false;
        bool previousUpcomingCovered = false;
        size_t downloadedCount = 0;
        bool stale = context->settingsGeneration.load() != syncGeneration;
        if (anySucceeded && !stale) {
            downloadedCount = sync.events.size();
            std::vector<CalendarEvent> cachedEvents;
            std::vector<CalendarEvent> cachedUpcomingEvents;
            char cachedWindowStart[17] {};
            char cachedWindowEnd[17] {};
            bool cachedFullCalendarAvailable = false;
            bool cachedFullCalendarHasTiming = false;
            stale = !updateCalendarData(
                context, syncGeneration, sync.fullSucceeded, std::move(sync.events),
                sync.upcomingSucceeded, std::move(sync.upcomingEvents),
                sync.upcomingWindowStart, sync.upcomingWindowEnd,
                cachedEvents, cachedUpcomingEvents, cachedWindowStart, cachedWindowEnd,
                cachedFullCalendarAvailable, cachedFullCalendarHasTiming);
            if (!stale && context->settingsGeneration.load() == syncGeneration) {
                cached = calendarSaveCache(settings, cachedEvents, cachedUpcomingEvents,
                                           cachedFullCalendarAvailable, cachedFullCalendarHasTiming,
                                           cachedWindowStart, cachedWindowEnd);
                if (sync.fullSucceeded && !sync.upcomingSucceeded) {
                    const int64_t now = static_cast<int64_t>(time(nullptr));
                    agendaClockValid = now >= 1735689600;
                    if (agendaClockValid) {
                        std::vector<CalendarEvent> agendaEvents;
                        localAgendaComplete = calendarExpandEventsForInterval(
                            cachedEvents, now, now + 30 * 24 * 60 * 60, agendaEvents);
                        previousUpcomingCovered = calendarUpcomingWindowCoversNow(
                            cachedWindowStart, cachedWindowEnd);
                    }
                }
                stale = context->settingsGeneration.load() != syncGeneration;
            } else if (!stale) {
                stale = true;
            }
        }

        if (stale) {
            copyText(message, sizeof(message),
                     tr("Sync discarded because calendar settings changed."));
        } else if (sync.fullSucceeded && sync.upcomingSucceeded) {
            if (cached) {
                snprintf(message, sizeof(message), tr("Downloaded %zu calendar events."),
                         downloadedCount);
            } else {
                copyText(message, sizeof(message),
                         tr("Calendar downloaded, but its local cache could not be saved."));
            }
        } else if (sync.upcomingSucceeded) {
            snprintf(message, sizeof(message), tr("Agenda updated; full refresh failed: %s%s"),
                     sync.fullError, cached ? "" : tr("; cache not saved."));
        } else if (sync.fullSucceeded) {
            const char* agendaStatus = !agendaClockValid ? tr("Agenda unavailable")
                : localAgendaComplete ? tr("Agenda rebuilt")
                : previousUpcomingCovered ? tr("Agenda uses previous report") : tr("Agenda incomplete");
            snprintf(message, sizeof(message), tr("%s; upcoming report failed: %s%s"),
                     agendaStatus, sync.upcomingError, cached ? "" : tr("; cache not saved."));
        } else {
            copyText(message, sizeof(message), sync.fullError);
        }
        if (stale) {
            setTransientStatus(context, message);
        } else {
            setStatusForGeneration(context, syncGeneration, message);
        }
        lvgl_lock();
        refreshEventList(context);
        lvgl_unlock();
    }
}
