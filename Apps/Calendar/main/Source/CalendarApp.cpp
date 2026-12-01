#include "CalendarApp.h"

#include "DayButton.h"
#include "EventList.h"
#include "WeekStrip.h"

#include <AppLocalisation.h>

#include <app/event.h>
#include <app/paths.h>
#include <lvgl/lvgl.h>
#include <lvgl/devices/indev.h>
#include <lvgl/fonts.h>
#include <lvgl/icons/shared.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/system_bars.h>
#include <tactility/error.h>
#include <tactility/preferences.h>
#include <esp_random.h>

#include <algorithm>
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
    const bool content = !context->settingsVisible;
    const bool monthPage = !context->splitLayout && context->page == CalendarPage::Month;
    const bool monthShown = context->splitLayout || monthPage;
    const CalendarDate today = context->shownToday;
    const bool away = !context->followToday ||
        (monthShown && (context->displayYear != today.year || context->displayMonth != today.month));

    setToolbarButton(context->todayButton, content && away);
    setToolbarButton(context->previousButton, content && monthShown);
    setToolbarButton(context->nextButton, content && monthShown);
    setToolbarButton(context->viewButton, content && !context->splitLayout);
    lv_label_set_text(lv_obj_get_child(context->viewButton, 0),
        monthPage ? LVGL_ICON_SHARED_LISTS : LVGL_ICON_SHARED_CALENDAR_MONTH);

    std::string title = tr("Calendar");
    if (content && monthShown) {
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
    lv_obj_set_hidden(context->contentPanel, context->settingsVisible);
    lv_obj_set_hidden(context->settingsPanel, !context->settingsVisible);
    if (!context->splitLayout) {
        const bool monthPage = context->page == CalendarPage::Month;
        lv_obj_set_hidden(context->monthGrid.panel, !monthPage);
        lv_obj_set_hidden(context->agendaPanel, monthPage);
        if (context->weekStrip != nullptr) lv_obj_set_hidden(context->weekStrip, monthPage);
    }
    refreshToolbar(context);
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
    app_event_emit_close(context->appInstanceId);
}

void onOpenSettings(lv_event_t* event) {
    auto* context = static_cast<CalendarContext*>(lv_event_get_user_data(event));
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
    if (context->splitLayout) {
        if (context->settingsVisible) showSettings(context, false);
        changeMonth(context, -1);
    } else {
        setCalendarPage(context, CalendarPage::Month);
    }
}

void onNextPage(void* userData) {
    auto* context = static_cast<CalendarContext*>(userData);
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
    eventListAddEvents(context->agendaPanel, *shownEvents, context->shownToday, context->shownToday);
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
        eventListAddEvents(context->agendaPanel, events, date, context->shownToday);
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

    context->toolbar = lvgl_toolbar_create(parent, tr("Calendar"));
    lv_obj_align(context->toolbar, LV_ALIGN_TOP_MID, 0, 0);
    lvgl_toolbar_set_nav_action(context->toolbar, LV_SYMBOL_CLOSE, onClose, context);
    context->todayButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_CIRCLE, onToday, context);
    context->previousButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_KEYBOARD_ARROW_LEFT, onPreviousMonth, context);
    context->nextButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_KEYBOARD_ARROW_RIGHT, onNextMonth, context);
    context->viewButton = addToolbarButton(context->toolbar, LVGL_ICON_SHARED_CALENDAR_MONTH, onToggleView, context);
    addToolbarButton(context->toolbar, LVGL_ICON_SHARED_SETTINGS, onOpenSettings, context);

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
    refreshAll(context);
    if (!context->settingsVisible) focusContent(context);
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
}

void calendarProcessRequests(CalendarContext* context) {
    const uint32_t requests = context->requests.exchange(0);
    if (requests == 0) return;

    if ((requests & REQUEST_SAVE) != 0) {
        saveSettings(context);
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
