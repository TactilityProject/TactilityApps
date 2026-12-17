// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CalendarDate.h"

#include <cstddef>
#include <cstdint>
#include <string>

enum class CalendarRepeat {
    None,
    Daily,
    Weekly,
    Monthly,
    Yearly,
    // A rule of the server's event that the form can't show. It is kept as it is.
    Custom,
};

enum class CalendarRepeatEnd {
    Never,
    Count,
    Until,
};

// Which occurrences of a repeating event an edit changes.
enum class CalendarEventScope {
    This,
    All,
};

struct CalendarEventDraft {
    char title[112] {};
    CalendarDate date {};
    int startMinutes = 9 * 60;
    int endMinutes = 10 * 60;
    bool allDay = false;
    CalendarRepeat repeat = CalendarRepeat::None;
    int interval = 1;
    // Bit 0 is Monday, as in calendarWeekday().
    uint8_t weekdays = 0;
    CalendarRepeatEnd repeatEnd = CalendarRepeatEnd::Never;
    int count = 10;
    CalendarDate until {};

    // Only for editing a stored event.
    bool editing = false;
    bool partOfSeries = false;
    CalendarEventScope scope = CalendarEventScope::All;
    // Days from the start date to the last day of the event.
    int endDayOffset = 0;
    bool endZoneDiffers = false;
    // TZID or "UTC" of the start, empty for floating and all-day events.
    char zone[64] {};
};

// Sets the start date. The weekdays of a stored event move with it.
void calendarMoveDraftDate(CalendarEventDraft& draft, const CalendarDate& date);
// Sets whether an event that ended on the day after its start still does, after its times changed.
void calendarUpdateDraftEndDay(CalendarEventDraft& draft, const CalendarEventDraft& original);

// Writes a VCALENDAR with one VEVENT in floating local time. Returns false when the draft is not a valid event.
// stamp is the DTSTAMP in UTC, "YYYYMMDDTHHMMSSZ".
bool calendarBuildEventIcs(const CalendarEventDraft& draft, const char* uid, const char* stamp, std::string& output);

// Appends one content line, folded and ended with CRLF.
void calendarAppendIcsLine(std::string& output, const std::string& line);
// Appends text with the escapes of a TEXT value.
void calendarAppendIcsText(std::string& output, const char* text);
// The RRULE value of a draft that repeats. untilValue is used when the rule ends on a date.
std::string calendarRepeatRule(const CalendarEventDraft& draft, const std::string& untilValue);
// Copies text and cuts it between characters when it doesn't fit.
void calendarCopyText(char* target, size_t size, const char* source);
