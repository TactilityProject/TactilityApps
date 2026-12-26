#pragma once

#include <app/instance.h>

#include <AppLocalisation.h>
#include "CalendarDate.h"
#include "CalendarIcsEditor.h"
#include "CalendarIcsWriter.h"
#include "CalendarSync.h"
#include "EventList.h"
#include "MonthGrid.h"
#include <lvgl.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/concurrent/task_event_group.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

enum class CalendarPage {
    Agenda,
    Month,
};

// The date that the calendar of the event form picks.
enum class CalendarDateTarget {
    None,
    Start,
    Until
};

struct CalendarEventForm {
    lv_obj_t* panel = nullptr;
    // Takes the place of the panel while a date is picked.
    lv_obj_t* picker = nullptr;
    lv_obj_t* pickerTitle = nullptr;
    MonthGrid pickerGrid {};
    lv_obj_t* titleInput = nullptr;
    lv_obj_t* dateRow = nullptr;
    lv_obj_t* dateLabel = nullptr;
    lv_obj_t* allDaySwitch = nullptr;
    lv_obj_t* timeBox = nullptr;
    // The value labels of the start hour, start minute, end hour and end minute.
    lv_obj_t* timeValues[4] {};
    lv_obj_t* repeatChips[5] {};
    lv_obj_t* intervalRow = nullptr;
    lv_obj_t* intervalBox = nullptr;
    lv_obj_t* weekdayRow = nullptr;
    lv_obj_t* weekdayChips[7] {};
    lv_obj_t* endRow = nullptr;
    lv_obj_t* endChips[3] {};
    lv_obj_t* countRow = nullptr;
    lv_obj_t* countBox = nullptr;
    lv_obj_t* untilRow = nullptr;
    lv_obj_t* untilLabel = nullptr;
    lv_obj_t* status = nullptr;
    lv_obj_t* saveButton = nullptr;
    lv_obj_t* zoneLabel = nullptr;
    lv_obj_t* spanLabel = nullptr;
    lv_obj_t* scopeBox = nullptr;
    lv_obj_t* scopeChips[2] {};
    lv_obj_t* repeatBox = nullptr;
    lv_obj_t* customChip = nullptr;
    // Set while the widgets show the draft, so that their change events don't write it back.
    bool loading = false;
};

struct CalendarContext {
    AppInstanceId appInstanceId = 0;
    WindowId window = 0;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t requestBit = 0;
    std::atomic<uint32_t> requests {0};
    std::atomic<uint32_t> settingsGeneration {0};

    std::mutex settingsMutex;
    char calendarUrl[256] {};
    char username[96] {};
    char password[96] {};
    char cacheIdentity[17] {};
    char status[256] = tr_noop("Configure a CalDAV calendar to get started.");
    std::vector<CalendarEvent> events;
    std::vector<CalendarEvent> upcomingEvents;
    bool fullCalendarAvailable = false;
    bool fullCalendarHasTiming = false;
    uint32_t fullCalendarGeneration = 0;
    uint32_t upcomingEventsGeneration = 0;
    char upcomingWindowStart[17] {};
    char upcomingWindowEnd[17] {};
    bool statusShouldExpire = false;

    bool settingsVisible = false;
    bool splitLayout = false;
    // Ignored by the split layout, which shows both.
    CalendarPage page = CalendarPage::Agenda;
    // While true, the list runs from now and the selection is today, also after midnight.
    // After picking a day it is false, and selectedDate is used.
    bool followToday = true;
    CalendarDate selectedDate {};
    CalendarDate shownToday {};
    int displayYear = 0;
    int displayMonth = 0;
    lv_obj_t* toolbar = nullptr;
    lv_obj_t* todayButton = nullptr;
    lv_obj_t* previousButton = nullptr;
    lv_obj_t* nextButton = nullptr;
    lv_obj_t* viewButton = nullptr;
    lv_obj_t* contentPanel = nullptr;
    lv_obj_t* agendaPanel = nullptr;
    lv_obj_t* weekStrip = nullptr;
    MonthGrid monthGrid {};
    lv_point_t stripPressPoint {};
    CalendarDate stripPressDate {};
    lv_obj_t* settingsPanel = nullptr;
    lv_obj_t* statusLabel = nullptr;
    lv_timer_t* statusTimer = nullptr;
    lv_timer_t* agendaCoverageTimer = nullptr;
    // Closes the event form after its changes were discarded.
    lv_timer_t* discardTimer = nullptr;
    bool agendaCoverageExpired = false;
    int64_t agendaWindowStart = 0;
    int64_t agendaNextRefresh = 0;
    bool agendaUsesLocalCalendar = false;
    lv_obj_t* urlInput = nullptr;
    lv_obj_t* usernameInput = nullptr;
    lv_obj_t* passwordInput = nullptr;

    lv_obj_t* addEventButton = nullptr;
    lv_obj_t* settingsButton = nullptr;
    CalendarEventForm eventForm {};
    bool eventFormVisible = false;
    bool eventUploading = false;
    CalendarEventDraft eventDraft {};
    CalendarDateTarget dateTarget = CalendarDateTarget::None;
    // The month that the calendar of the event form shows.
    int pickerYear = 0;
    int pickerMonth = 0;
    // Copied from eventDraft on Save, read by the app task under settingsMutex.
    CalendarEventDraft pendingEvent {};
    uint32_t pendingEventGeneration = 0;
    // The event as it was loaded, to tell what the user changed.
    CalendarEventDraft originalEvent {};
    // One per row of the agenda.
    tt::std::vector<CalendarEventRef> eventRefs;
    bool eventLoading = false;
    // The row that was tapped, under settingsMutex.
    CalendarEventRef pickedEvent {};
    // The object being edited. Only the app task uses it.
    CalendarObject editObject {};
    char editUid[256] {};
    char editLocalId[20] {};
    // The last object uploaded as a new event, to send it again under the same ID after a lost reply.
    // Only the app task uses them.
    std::string sentIcs;
    char sentUid[40] {};
    char sentStamp[17] {};
};

void calendarLoadSettings(CalendarContext* context);
void calendarLoadCachedEvents(CalendarContext* context);
void calendarCreateWidgets(lv_obj_t* parent, CalendarContext* context);
void calendarDestroyWidgets(lv_event_t* event);
void calendarProcessRequests(CalendarContext* context);
