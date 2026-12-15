#pragma once

#include "CalendarData.h"

#include <cstddef>
#include <string>
#include <vector>

struct CalendarSyncSettings {
    char calendarUrl[256] {};
    char username[96] {};
    char password[96] {};
    char cacheIdentity[17] {};
};

struct CalendarSyncResult {
    bool fullSucceeded = false;
    bool upcomingSucceeded = false;
    std::vector<CalendarEvent> events;
    std::vector<CalendarEvent> upcomingEvents;
    char upcomingWindowStart[17] {};
    char upcomingWindowEnd[17] {};
    char fullError[192] {};
    char upcomingError[192] {};
};

bool calendarSyncCalendar(const CalendarSyncSettings& settings, CalendarSyncResult& sync);
// Reads the object of an event from the server. reply is the whole multistatus reply.
bool calendarFetchEvent(const CalendarSyncSettings& settings, const char* uid, CalendarObject& object,
                        std::string& reply, char* message, size_t messageSize);
// Replaces an object that calendarFetchEvent() read, unless it changed on the server since. object.href is its URL.
bool calendarUpdateEvent(const CalendarSyncSettings& settings, const CalendarObject& object, const std::string& ics,
                         char* message, size_t messageSize);
// Uploads the object as <uid>.ics into the collection, unless an object with that name exists.
// exists is set when it does.
bool calendarCreateEvent(const CalendarSyncSettings& settings, const char* uid, const std::string& ics,
                         char* message, size_t messageSize, bool* exists = nullptr);
bool calendarUpcomingWindowCoversNow(const char* windowStart, const char* windowEnd);
bool calendarSaveCache(const CalendarSyncSettings& settings,
                       const std::vector<CalendarEvent>& events,
                       const std::vector<CalendarEvent>& upcomingEvents,
                       bool fullCalendarAvailable,
                       bool fullCalendarHasTiming,
                       const char* upcomingWindowStart,
                       const char* upcomingWindowEnd);
bool calendarLoadCache(const CalendarSyncSettings& settings,
                       std::vector<CalendarEvent>& events,
                       std::vector<CalendarEvent>& upcomingEvents,
                       bool& fullCalendarAvailable,
                       bool& fullCalendarHasTiming,
                       char* upcomingWindowStart, size_t upcomingWindowStartSize,
                       char* upcomingWindowEnd, size_t upcomingWindowEndSize,
                       bool& found, bool& matchesSettings);
