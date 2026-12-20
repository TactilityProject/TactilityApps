// SPDX-License-Identifier: GPL-3.0-or-later
#include "CalendarIcsWriter.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

// RFC 5545 folds lines at 75 octets, continuation lines start with a space, which takes one of them.
constexpr size_t FOLD_BYTES = 75;
constexpr const char* WEEKDAY_CODES[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};

// The iCalendar form "YYYYMMDD".
std::string dateValue(const CalendarDate& date) {
    char value[16] {};
    snprintf(value, sizeof(value), "%04d%02d%02d", date.year, date.month, date.day);
    return value;
}

std::string timeValue(const CalendarEventDraft& draft, int minutes) {
    char value[16] {};
    snprintf(value, sizeof(value), "T%02d%02d00", minutes / 60, minutes % 60);
    return dateValue(draft.date) + value;
}

bool isValidDraft(const CalendarEventDraft& draft) {
    if (draft.title[0] == '\0' || draft.date.year == 0) return false;
    if (!draft.allDay && draft.endMinutes <= draft.startMinutes) return false;
    if (draft.repeat == CalendarRepeat::None) return true;
    if (draft.repeat == CalendarRepeat::Custom) return false;
    if (draft.interval < 1) return false;
    if (draft.repeat == CalendarRepeat::Weekly && draft.weekdays == 0) return false;
    if (draft.repeatEnd == CalendarRepeatEnd::Count && draft.count < 1) return false;
    if (draft.repeatEnd == CalendarRepeatEnd::Until && dateValue(draft.until) < dateValue(draft.date)) return false;
    return true;
}

} // namespace

void calendarMoveDraftDate(CalendarEventDraft& draft, const CalendarDate& date) {
    const int before = calendarWeekday(draft.date);
    const int after = calendarWeekday(date);
    draft.date = date;
    if (draft.editing) {
        const int shift = (after - before + 7) % 7;
        draft.weekdays = static_cast<uint8_t>(((draft.weekdays << shift) | (draft.weekdays >> (7 - shift))) & 0x7F);
    } else if (draft.weekdays == (1U << before)) {
        draft.weekdays = static_cast<uint8_t>(1U << after);
    }
    // The start's weekday is always part of a weekly rule.
    if (draft.repeat == CalendarRepeat::Weekly) draft.weekdays |= static_cast<uint8_t>(1U << after);
}

void calendarUpdateDraftEndDay(CalendarEventDraft& draft, const CalendarEventDraft& original) {
    if (!draft.editing || draft.endZoneDiffers || original.allDay || original.endDayOffset != 1 ||
        original.endMinutes >= original.startMinutes) {
        return;
    }
    draft.endDayOffset = draft.endMinutes > draft.startMinutes ? 0 : 1;
}

void calendarCopyText(char* target, size_t size, const char* source) {
    if (size == 0) return;
    size_t length = strlen(source);
    if (length >= size) {
        length = size - 1;
        while (length > 0 && (static_cast<unsigned char>(source[length]) & 0xC0) == 0x80) --length;
    }
    memcpy(target, source, length);
    target[length] = '\0';
}

void calendarAppendIcsLine(std::string& output, const std::string& line) {
    size_t position = 0;
    size_t limit = FOLD_BYTES;
    while (line.size() - position > limit) {
        size_t cut = position + limit;
        while (cut > position && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) --cut;
        if (cut == position) cut = position + limit;
        output.append(line, position, cut - position);
        output += "\r\n ";
        position = cut;
        limit = FOLD_BYTES - 1;
    }
    output.append(line, position, std::string::npos);
    output += "\r\n";
}

void calendarAppendIcsText(std::string& output, const char* text) {
    for (const char* c = text; *c != '\0'; ++c) {
        switch (*c) {
            case '\\': output += "\\\\"; break;
            case ';': output += "\\;"; break;
            case ',': output += "\\,"; break;
            case '\n': output += "\\n"; break;
            case '\r': break;
            default: output.push_back(*c); break;
        }
    }
}

std::string calendarRepeatRule(const CalendarEventDraft& draft, const std::string& untilValue) {
    std::string rule = "FREQ=";
    switch (draft.repeat) {
        case CalendarRepeat::Daily: rule += "DAILY"; break;
        case CalendarRepeat::Weekly: rule += "WEEKLY"; break;
        case CalendarRepeat::Monthly: rule += "MONTHLY"; break;
        case CalendarRepeat::Yearly: rule += "YEARLY"; break;
        case CalendarRepeat::None:
        case CalendarRepeat::Custom: break;
    }
    if (draft.interval > 1) rule += ";INTERVAL=" + std::to_string(draft.interval);
    if (draft.repeat == CalendarRepeat::Weekly) {
        // The start always occurs, so its weekday is part of the rule.
        const uint8_t weekdays = draft.weekdays | static_cast<uint8_t>(1U << calendarWeekday(draft.date));
        rule += ";BYDAY=";
        bool first = true;
        for (int day = 0; day < 7; ++day) {
            if ((weekdays & (1U << day)) == 0) continue;
            if (!first) rule += ",";
            rule += WEEKDAY_CODES[day];
            first = false;
        }
    }
    if (draft.repeatEnd == CalendarRepeatEnd::Count) {
        rule += ";COUNT=" + std::to_string(draft.count);
    } else if (draft.repeatEnd == CalendarRepeatEnd::Until) {
        rule += ";UNTIL=" + untilValue;
    }
    return rule;
}

bool calendarBuildEventIcs(const CalendarEventDraft& draft, const char* uid, const char* stamp, std::string& output) {
    if (uid == nullptr || stamp == nullptr || !isValidDraft(draft)) return false;

    output.clear();
    calendarAppendIcsLine(output, "BEGIN:VCALENDAR");
    calendarAppendIcsLine(output, "VERSION:2.0");
    calendarAppendIcsLine(output, "PRODID:-//Tactility//Calendar//EN");
    calendarAppendIcsLine(output, "BEGIN:VEVENT");
    calendarAppendIcsLine(output, std::string("UID:") + uid);
    calendarAppendIcsLine(output, std::string("DTSTAMP:") + stamp);
    if (draft.allDay) {
        calendarAppendIcsLine(output, "DTSTART;VALUE=DATE:" + dateValue(draft.date));
        calendarAppendIcsLine(output, "DTEND;VALUE=DATE:" + dateValue(calendarAddDays(draft.date, 1)));
    } else {
        calendarAppendIcsLine(output, "DTSTART:" + timeValue(draft, draft.startMinutes));
        calendarAppendIcsLine(output, "DTEND:" + timeValue(draft, draft.endMinutes));
    }
    std::string summary = "SUMMARY:";
    calendarAppendIcsText(summary, draft.title);
    calendarAppendIcsLine(output, summary);
    if (draft.repeat != CalendarRepeat::None) {
        const std::string until = dateValue(draft.until) + (draft.allDay ? "" : "T235959");
        calendarAppendIcsLine(output, "RRULE:" + calendarRepeatRule(draft, until));
    }
    calendarAppendIcsLine(output, "END:VEVENT");
    calendarAppendIcsLine(output, "END:VCALENDAR");
    return true;
}
