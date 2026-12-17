// SPDX-License-Identifier: GPL-3.0-or-later
#include "CalendarIcsEditor.h"

#include "CalendarData.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <vector>

namespace {

using Lines = std::vector<std::string>;

// The lines from BEGIN:VEVENT to END:VEVENT, both included.
struct Component {
    size_t begin = 0;
    size_t end = 0;
};

struct Property {
    std::string name;
    // With the leading ';', empty without parameters.
    std::string params;
    std::string value;
};

// A DTSTART, DTEND or RECURRENCE-ID value.
struct IcsTime {
    CalendarDate date {};
    int minutes = 0;
    std::string seconds = "00";
    bool allDay = false;
    bool utc = false;
    std::string params;
    std::string zone;
};

struct Timing {
    IcsTime start;
    IcsTime end;
    bool hasEnd = false;
    bool hasDuration = false;
};

struct Object {
    Lines lines;
    Component master;
    std::vector<Component> overrides;
    // The end line of the last VEVENT of the object.
    size_t lastEventEnd = 0;
    bool hasMaster = false;
    bool series = false;
};

bool isSame(const std::string& left, const char* right) {
    return strcasecmp(left.c_str(), right) == 0;
}

Lines unfold(const std::string& ics) {
    Lines lines;
    size_t position = 0;
    while (position < ics.size()) {
        size_t end = ics.find('\n', position);
        if (end == std::string::npos) end = ics.size();
        size_t length = end - position;
        if (length > 0 && ics[position + length - 1] == '\r') --length;
        if (length > 0 && (ics[position] == ' ' || ics[position] == '\t') && !lines.empty()) {
            lines.back().append(ics, position + 1, length - 1);
        } else if (length > 0) {
            lines.emplace_back(ics, position, length);
        }
        position = end + 1;
    }
    return lines;
}

Property splitProperty(const std::string& line) {
    Property property;
    bool quoted = false;
    size_t nameEnd = std::string::npos;
    size_t colon = std::string::npos;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"') quoted = !quoted;
        if (quoted) continue;
        if (nameEnd == std::string::npos && (line[i] == ';' || line[i] == ':')) nameEnd = i;
        if (line[i] == ':') {
            colon = i;
            break;
        }
    }
    if (colon == std::string::npos) return property;
    property.name = line.substr(0, nameEnd);
    property.params = line.substr(nameEnd, colon - nameEnd);
    property.value = line.substr(colon + 1);
    return property;
}

// The line of a property of the event itself, not of an alarm in it.
size_t findProperty(const Lines& lines, const Component& component, const char* name) {
    int depth = 0;
    for (size_t i = component.begin + 1; i < component.end; ++i) {
        const Property property = splitProperty(lines[i]);
        if (isSame(property.name, "BEGIN")) ++depth;
        else if (isSame(property.name, "END")) --depth;
        else if (depth == 0 && isSame(property.name, name)) return i;
    }
    return std::string::npos;
}

bool readProperty(const Lines& lines, const Component& component, const char* name, Property& property) {
    const size_t line = findProperty(lines, component, name);
    if (line == std::string::npos) return false;
    property = splitProperty(lines[line]);
    return true;
}

// Days since 1970-01-01.
int64_t daySerial(const CalendarDate& date) {
    const int year = date.year - (date.month <= 2 ? 1 : 0);
    const int era = year / 400;
    const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
    const unsigned month = static_cast<unsigned>(date.month);
    const unsigned dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + date.day - 1;
    const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return static_cast<int64_t>(era) * 146097 + dayOfEra - 719468;
}

int daysBetween(const CalendarDate& from, const CalendarDate& to) {
    return static_cast<int>(daySerial(to) - daySerial(from));
}

bool isDigits(const std::string& text, size_t begin, size_t count) {
    if (text.size() < begin + count) return false;
    for (size_t i = begin; i < begin + count; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
    }
    return true;
}

int number(const std::string& text, size_t begin, size_t count) {
    return atoi(text.substr(begin, count).c_str());
}

bool parseDate(const std::string& value, CalendarDate& date) {
    if (!isDigits(value, 0, 8)) return false;
    date = {number(value, 0, 4), number(value, 4, 2), number(value, 6, 2)};
    return date.month >= 1 && date.month <= 12 && date.day >= 1 && date.day <= 31;
}

// The value of a parameter. Names are case-insensitive, values keep their case.
std::string parameterValue(const std::string& params, const char* name) {
    const size_t nameLength = strlen(name);
    size_t position = 0;
    while (position < params.size()) {
        if (params[position] == ';') ++position;
        size_t end = position;
        bool quoted = false;
        while (end < params.size() && (quoted || params[end] != ';')) {
            if (params[end] == '"') quoted = !quoted;
            ++end;
        }
        if (end - position > nameLength && params[position + nameLength] == '=' &&
            strncasecmp(params.c_str() + position, name, nameLength) == 0) {
            std::string value = params.substr(position + nameLength + 1, end - position - nameLength - 1);
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                value = value.substr(1, value.size() - 2);
            }
            return value;
        }
        position = end;
    }
    return "";
}

bool parseTime(const Property& property, IcsTime& time) {
    time = IcsTime {};
    time.params = property.params;
    time.zone = parameterValue(property.params, "TZID");
    const std::string& value = property.value;
    if (!parseDate(value, time.date)) return false;
    if (value.size() == 8) {
        time.allDay = true;
        return true;
    }
    if (value.size() < 15 || value[8] != 'T' || !isDigits(value, 9, 6)) return false;
    time.minutes = number(value, 9, 2) * 60 + number(value, 11, 2);
    time.seconds = value.substr(13, 2);
    time.utc = value.size() == 16 && value[15] == 'Z';
    return true;
}

std::string formatDate(const CalendarDate& date) {
    char value[16] {};
    snprintf(value, sizeof(value), "%04d%02d%02d", date.year, date.month, date.day);
    return value;
}

std::string formatTime(const IcsTime& time) {
    if (time.allDay) return formatDate(time.date);
    char clock[16] {};
    snprintf(clock, sizeof(clock), "T%02d%02d", time.minutes / 60, time.minutes % 60);
    return formatDate(time.date) + clock + time.seconds + (time.utc ? "Z" : "");
}

// Splits a DURATION such as "P1DT2H30M" into days and seconds. Negative ones are refused.
bool parseDuration(const std::string& value, int& days, int& seconds) {
    days = 0;
    seconds = 0;
    size_t i = 0;
    if (i < value.size() && value[i] == '+') ++i;
    if (i >= value.size() || value[i] != 'P') return false;
    int amount = 0;
    bool timePart = false;
    for (++i; i < value.size(); ++i) {
        const char c = value[i];
        if (c >= '0' && c <= '9') {
            amount = amount * 10 + (c - '0');
            if (amount > 1000000) return false;
            continue;
        }
        if (c == 'T') timePart = true;
        else if (c == 'W' && !timePart) days += amount * 7;
        else if (c == 'D' && !timePart) days += amount;
        else if (c == 'H' && timePart) seconds += amount * 3600;
        else if (c == 'M' && timePart) seconds += amount * 60;
        else if (c == 'S' && timePart) seconds += amount;
        else return false;
        amount = 0;
    }
    return true;
}

bool readTiming(const Lines& lines, const Component& component, Timing& timing) {
    Property property;
    if (!readProperty(lines, component, "DTSTART", property) || !parseTime(property, timing.start)) return false;
    timing.end = timing.start;
    timing.hasEnd = readProperty(lines, component, "DTEND", property);
    if (timing.hasEnd) {
        return parseTime(property, timing.end) && timing.end.allDay == timing.start.allDay;
    }
    timing.hasDuration = readProperty(lines, component, "DURATION", property);
    if (timing.hasDuration) {
        int days = 0;
        int seconds = 0;
        if (!parseDuration(property.value, days, seconds)) return false;
        const long long total = timing.start.minutes * 60LL + atoi(timing.start.seconds.c_str()) + seconds;
        timing.end.date = calendarAddDays(timing.start.date, days + static_cast<int>(total / 86400));
        timing.end.minutes = static_cast<int>(total % 86400 / 60);
        char endSeconds[4] {};
        snprintf(endSeconds, sizeof(endSeconds), "%02d", static_cast<int>(total % 60));
        timing.end.seconds = endSeconds;
    } else if (timing.start.allDay) {
        timing.end.date = calendarAddDays(timing.start.date, 1);
    }
    return true;
}

bool loadObject(const std::string& ics, const char* uid, Object& object) {
    object.lines = unfold(ics);
    Component component;
    bool inEvent = false;
    int depth = 0;
    for (size_t i = 0; i < object.lines.size(); ++i) {
        const Property property = splitProperty(object.lines[i]);
        if (isSame(property.name, "BEGIN")) {
            if (!inEvent && isSame(property.value, "VEVENT")) {
                inEvent = true;
                depth = 0;
                component.begin = i;
            } else if (inEvent) {
                ++depth;
            }
        } else if (inEvent && isSame(property.name, "END")) {
            if (depth > 0) {
                --depth;
                continue;
            }
            inEvent = false;
            component.end = i;
            object.lastEventEnd = i;
            Property eventUid;
            if (!readProperty(object.lines, component, "UID", eventUid) || eventUid.value != uid) continue;
            if (findProperty(object.lines, component, "RECURRENCE-ID") != std::string::npos) {
                object.overrides.push_back(component);
            } else if (!object.hasMaster) {
                object.master = component;
                object.hasMaster = true;
            }
        }
    }
    if (!object.hasMaster) return false;
    object.series = !object.overrides.empty() ||
        findProperty(object.lines, object.master, "RRULE") != std::string::npos;
    return true;
}

// The same form as CalendarEvent::recurrenceLocalId.
std::string localIdOf(const IcsTime& time) {
    if (time.allDay) return "D" + formatDate(time.date);
    char clock[16] {};
    snprintf(clock, sizeof(clock), "T%02d%02d", time.minutes / 60, time.minutes % 60);
    return (time.utc ? "U" : "L") + formatDate(time.date) + clock + time.seconds;
}

// The override or the generated occurrence that localId names. false when there is none.
struct Occurrence {
    bool isOverride = false;
    Component override;
    // The original start of the occurrence.
    IcsTime start;
};

bool findOccurrence(const Object& object, const char* localId, const Timing& master, Occurrence& occurrence) {
    for (const Component& component : object.overrides) {
        Property property;
        IcsTime time;
        if (readProperty(object.lines, component, "RECURRENCE-ID", property) && parseTime(property, time) &&
            localIdOf(time) == localId) {
            occurrence.isOverride = true;
            occurrence.override = component;
            occurrence.start = time;
            return true;
        }
    }
    CalendarDate date;
    if (strlen(localId) < 9 || !parseDate(localId + 1, date)) return false;
    occurrence.start = master.start;
    occurrence.start.date = date;
    // A list that the server expanded names occurrences in UTC, which doesn't match a series with a time zone.
    return localIdOf(occurrence.start) == localId;
}

int64_t civilSecondsOf(const IcsTime& time) {
    return daySerial(time.date) * 86400 + time.minutes * 60 + atoi(time.seconds.c_str());
}

// Seconds since 1970 in UTC. false for a floating time and for a zone that can't be resolved.
bool instantOf(const Lines& lines, const IcsTime& time, int64_t& instant) {
    if (time.allDay) return false;
    instant = civilSecondsOf(time);
    if (time.utc) return true;
    if (time.zone.empty()) return false;
    std::string unfolded;
    for (const std::string& line : lines) unfolded += line + '\n';
    int offset = 0;
    if (!calendarIcsZoneOffset(unfolded, time.zone, time.date.year, time.date.month, time.date.day,
                               time.minutes, offset)) {
        return false;
    }
    instant -= offset;
    return true;
}

// The last date of the series that an UNTIL value names.
bool parseUntil(const Lines& lines, const std::string& value, const IcsTime& start, CalendarDate& date) {
    IcsTime until;
    if (!parseTime({"UNTIL", "", value}, until)) return false;
    date = until.date;
    if (!until.allDay && until.utc) {
        // No offset reaches a whole day, so UNTIL is at most one local date away from its UTC date.
        // The occurrence on that local date can be after UNTIL, which makes the one before it the last.
        IcsTime last = start;
        last.date = calendarAddDays(until.date, 1);
        for (int i = 0; i < 4; ++i) {
            int64_t instant = 0;
            if (!instantOf(lines, last, instant)) break;
            if (instant <= civilSecondsOf(until)) {
                date = last.date;
                return true;
            }
            last.date = calendarAddDays(last.date, -1);
        }
    }
    // Without the zone's offset, only the value that untilValue() writes is known.
    const int minutes = start.minutes + 12 * 60;
    if (!until.allDay && until.utc && (start.utc || !start.zone.empty()) && until.seconds == start.seconds &&
        until.minutes == minutes % (24 * 60)) {
        date = calendarAddDays(until.date, -(minutes / (24 * 60)));
    }
    return true;
}

// The UNTIL value of a rule, empty when it has none.
std::string untilOf(const std::string& rule) {
    size_t begin = 0;
    while (begin < rule.size()) {
        size_t end = rule.find(';', begin);
        if (end == std::string::npos) end = rule.size();
        if (strncasecmp(rule.c_str() + begin, "UNTIL=", 6) == 0) return rule.substr(begin + 6, end - begin - 6);
        begin = end + 1;
    }
    return "";
}

// Moves the time of UNTIL along with the start, so that the rule keeps the same occurrences.
void shiftUntil(std::string& rule, int minutes) {
    size_t begin = 0;
    while (begin < rule.size() && strncasecmp(rule.c_str() + begin, "UNTIL=", 6) != 0) {
        const size_t separator = rule.find(';', begin);
        begin = separator == std::string::npos ? rule.size() : separator + 1;
    }
    if (begin >= rule.size()) return;
    begin += 6;
    size_t end = rule.find(';', begin);
    if (end == std::string::npos) end = rule.size();
    IcsTime until;
    if (!parseTime({"UNTIL", "", rule.substr(begin, end - begin)}, until) || until.allDay) return;
    // The end of a local day already includes any start on it.
    if (!until.utc && until.minutes == 24 * 60 - 1 && until.seconds == "59") return;
    const int total = until.minutes + minutes;
    const int days = total >= 0 ? total / (24 * 60) : -((-total + 24 * 60 - 1) / (24 * 60));
    if (!until.utc && days > 0) {
        // A floating UNTIL names the last date itself, so it stays on it.
        until.minutes = 24 * 60 - 1;
        until.seconds = "59";
    } else {
        until.date = calendarAddDays(until.date, days);
        until.minutes = total - days * 24 * 60;
    }
    rule.replace(begin, end - begin, formatTime(until));
}

void readRule(const Lines& lines, const std::string& rule, const IcsTime& start, CalendarEventDraft& draft) {
    static constexpr const char* CODES[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
    bool custom = false;
    int monthDay = 0;
    int month = 0;
    bool hasWeekStart = false;
    draft.repeat = CalendarRepeat::Custom;
    size_t position = 0;
    while (position < rule.size()) {
        size_t end = rule.find(';', position);
        if (end == std::string::npos) end = rule.size();
        const std::string part = rule.substr(position, end - position);
        position = end + 1;
        const size_t equals = part.find('=');
        if (equals == std::string::npos) continue;
        const std::string key = part.substr(0, equals);
        const std::string value = part.substr(equals + 1);
        if (isSame(key, "FREQ")) {
            if (isSame(value, "DAILY")) draft.repeat = CalendarRepeat::Daily;
            else if (isSame(value, "WEEKLY")) draft.repeat = CalendarRepeat::Weekly;
            else if (isSame(value, "MONTHLY")) draft.repeat = CalendarRepeat::Monthly;
            else if (isSame(value, "YEARLY")) draft.repeat = CalendarRepeat::Yearly;
            else custom = true;
        } else if (isSame(key, "INTERVAL")) {
            draft.interval = atoi(value.c_str());
            custom = custom || draft.interval < 1 || draft.interval > 99;
        } else if (isSame(key, "COUNT")) {
            draft.count = atoi(value.c_str());
            draft.repeatEnd = CalendarRepeatEnd::Count;
            custom = custom || draft.count < 1 || draft.count > 99;
        } else if (isSame(key, "UNTIL")) {
            draft.repeatEnd = CalendarRepeatEnd::Until;
            custom = custom || !parseUntil(lines, value, start, draft.until);
        } else if (isSame(key, "BYDAY")) {
            size_t item = 0;
            while (item < value.size()) {
                size_t itemEnd = value.find(',', item);
                if (itemEnd == std::string::npos) itemEnd = value.size();
                const std::string code = value.substr(item, itemEnd - item);
                item = itemEnd + 1;
                bool found = false;
                for (int day = 0; day < 7; ++day) {
                    if (isSame(code, CODES[day])) {
                        draft.weekdays |= static_cast<uint8_t>(1U << day);
                        found = true;
                    }
                }
                custom = custom || !found;
            }
        } else if (isSame(key, "BYMONTHDAY")) {
            monthDay = value.find(',') == std::string::npos ? atoi(value.c_str()) : -1;
        } else if (isSame(key, "BYMONTH")) {
            month = value.find(',') == std::string::npos ? atoi(value.c_str()) : -1;
        } else if (isSame(key, "WKST")) {
            hasWeekStart = true;
        } else {
            custom = true;
        }
    }
    const bool weekly = draft.repeat == CalendarRepeat::Weekly;
    const bool yearly = draft.repeat == CalendarRepeat::Yearly;
    // These only say what the start already says.
    if (monthDay != 0) {
        custom = custom || monthDay != start.date.day ||
            !(draft.repeat == CalendarRepeat::Monthly || (yearly && month != 0));
    }
    if (month != 0) custom = custom || !yearly || month != start.date.month;
    if (!weekly && draft.weekdays != 0) custom = true;
    // The first day of the week changes which weeks an interval skips.
    if (weekly && hasWeekStart && draft.interval > 1) custom = true;
    if (weekly && draft.weekdays == 0) draft.weekdays = static_cast<uint8_t>(1U << calendarWeekday(start.date));
    if (custom) {
        draft.repeat = CalendarRepeat::Custom;
        draft.repeatEnd = CalendarRepeatEnd::Never;
        draft.interval = CalendarEventDraft {}.interval;
        draft.count = CalendarEventDraft {}.count;
    }
}

void copyTitle(const std::string& value, char* title, size_t size) {
    std::string text;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            ++i;
            text.push_back(value[i] == 'n' || value[i] == 'N' ? ' ' : value[i]);
        } else {
            text.push_back(value[i]);
        }
    }
    calendarCopyText(title, size, text.c_str());
}

// Replaces the line of a property, or adds one before the alarms of the event.
void setProperty(Object& object, Component& component, const char* name, const std::string& params,
                 const std::string& value) {
    std::string line = name + params + ":" + value;
    const size_t existing = findProperty(object.lines, component, name);
    if (existing != std::string::npos) {
        object.lines[existing] = std::move(line);
        return;
    }
    size_t position = component.begin + 1;
    while (position < component.end && !isSame(splitProperty(object.lines[position]).name, "BEGIN")) ++position;
    object.lines.insert(object.lines.begin() + position, std::move(line));
    ++component.end;
}

void removeProperty(Object& object, Component& component, const char* name) {
    size_t line = findProperty(object.lines, component, name);
    while (line != std::string::npos) {
        object.lines.erase(object.lines.begin() + line);
        --component.end;
        line = findProperty(object.lines, component, name);
    }
}

// Adds a changed occurrence as a copy of the series' event and returns its lines.
Component addOverride(Object& object, const Occurrence& occurrence) {
    Lines copy(object.lines.begin() + object.master.begin, object.lines.begin() + object.master.end + 1);
    const size_t position = object.lastEventEnd + 1;
    object.lines.insert(object.lines.begin() + position, copy.begin(), copy.end());
    Component component {position, position + copy.size() - 1};
    for (const char* name : {"RRULE", "RDATE", "EXDATE", "EXRULE"}) removeProperty(object, component, name);
    setProperty(object, component, "RECURRENCE-ID", occurrence.start.params, formatTime(occurrence.start));
    return component;
}

// Whether the VTIMEZONE of the object for this zone has offsets, and all of them are below 12 hours.
bool zoneOffsetsBelowHalfDay(const Lines& lines, const std::string& zone) {
    bool inZone = false;
    bool matches = false;
    bool found = false;
    for (const std::string& line : lines) {
        const Property property = splitProperty(line);
        if (isSame(property.name, "BEGIN") && isSame(property.value, "VTIMEZONE")) {
            inZone = true;
            matches = false;
        } else if (isSame(property.name, "END") && isSame(property.value, "VTIMEZONE")) {
            inZone = false;
        } else if (inZone && isSame(property.name, "TZID")) {
            matches = property.value == zone;
        } else if (inZone && matches && (isSame(property.name, "TZOFFSETFROM") || isSame(property.name, "TZOFFSETTO"))) {
            const std::string& value = property.value;
            if (value.size() < 5 || !isDigits(value, 1, 2) || number(value, 1, 2) >= 12) return false;
            found = true;
        }
    }
    return found;
}

// The UNTIL value for the last date. false when no value can be given that keeps the same occurrences.
bool untilValue(const Lines& lines, const CalendarEventDraft& draft, const IcsTime& start, std::string& value) {
    if (start.allDay) {
        value = formatDate(draft.until);
        return true;
    }
    if (!start.utc && start.zone.empty()) {
        value = formatDate(draft.until) + "T235959";
        return true;
    }
    IcsTime last = start;
    last.date = draft.until;
    int64_t instant = 0;
    if (instantOf(lines, last, instant)) {
        const int64_t day = instant >= 0 ? instant / 86400 : -((-instant + 86399) / 86400);
        const int shift = static_cast<int>(day - daySerial(draft.until));
        IcsTime until = start;
        until.date = calendarAddDays(draft.until, shift);
        until.minutes = static_cast<int>((instant - day * 86400) / 60);
        until.utc = true;
        value = formatTime(until);
        return true;
    }
    // UNTIL is UTC here, and the zone's offset isn't known. Half a day after the start on the last date
    // includes that occurrence and excludes the next one for offsets below 12 hours, which the object has to show.
    if (!start.utc && !zoneOffsetsBelowHalfDay(lines, start.zone)) return false;
    IcsTime until = start;
    const int minutes = start.minutes + 12 * 60;
    until.date = calendarAddDays(draft.until, minutes / (24 * 60));
    until.minutes = minutes % (24 * 60);
    until.utc = true;
    value = formatTime(until);
    return true;
}

// The start of a monthly or yearly series after one of its occurrences moved, which keeps the picked day of the month.
// false when the month of the start doesn't have that day.
bool moveSeriesStart(const CalendarDate& from, const CalendarDate& to, CalendarRepeat repeat, CalendarDate& start) {
    int month = to.month;
    int year = start.year + to.year - from.year;
    if (repeat == CalendarRepeat::Monthly) {
        const CalendarDate target =
            calendarAddMonths({start.year, start.month, 1}, (to.year - from.year) * 12 + to.month - from.month);
        year = target.year;
        month = target.month;
    }
    if (to.day > calendarDaysInMonth(year, month)) return false;
    start = {year, month, to.day};
    return true;
}

bool isBefore(const CalendarDate& left, const CalendarDate& right) {
    return daySerial(left) < daySerial(right);
}

} // namespace

bool calendarIcsHasUid(const std::string& ics, const char* uid) {
    Object object;
    return loadObject(ics, uid, object);
}

CalendarEditResult calendarReadEventDraft(const std::string& ics, const char* uid, const char* localId,
                                          CalendarEventDraft& draft) {
    Object object;
    if (!loadObject(ics, uid, object)) return CalendarEditResult::NotFound;
    Timing master;
    if (!readTiming(object.lines, object.master, master)) return CalendarEditResult::NotEditable;
    if (findProperty(object.lines, object.master, "RDATE") != std::string::npos) {
        return CalendarEditResult::NotEditable;
    }
    Property property;
    for (const Component& component : object.overrides) {
        if (readProperty(object.lines, component, "RECURRENCE-ID", property) &&
            !parameterValue(property.params, "RANGE").empty()) {
            return CalendarEditResult::NotEditable;
        }
    }

    Component target = object.master;
    Timing timing = master;
    CalendarDate date = master.start.date;
    const bool occurrencePicked = object.series && localId != nullptr && localId[0] != '\0';
    if (occurrencePicked) {
        Occurrence occurrence;
        if (!findOccurrence(object, localId, master, occurrence)) return CalendarEditResult::NotFound;
        if (occurrence.isOverride) {
            target = occurrence.override;
            if (!readTiming(object.lines, target, timing)) return CalendarEditResult::NotEditable;
            date = timing.start.date;
        } else {
            date = occurrence.start.date;
        }
    }
    if (readProperty(object.lines, target, "STATUS", property) && isSame(property.value, "CANCELLED")) {
        return CalendarEditResult::NotEditable;
    }
    int endDayOffset = daysBetween(timing.start.date, timing.end.date) - (timing.start.allDay ? 1 : 0);
    if (endDayOffset < 0) {
        if (!timing.start.allDay) return CalendarEditResult::NotEditable;
        endDayOffset = 0;
    }

    draft = CalendarEventDraft {};
    if (readProperty(object.lines, target, "SUMMARY", property)) {
        copyTitle(property.value, draft.title, sizeof(draft.title));
    }
    draft.date = date;
    draft.allDay = timing.start.allDay;
    if (!draft.allDay) {
        draft.startMinutes = timing.start.minutes;
        draft.endMinutes = timing.end.minutes;
    }
    draft.endDayOffset = endDayOffset;
    draft.endZoneDiffers = !draft.allDay &&
        (timing.end.zone != timing.start.zone || timing.end.utc != timing.start.utc);
    if (timing.start.utc) calendarCopyText(draft.zone, sizeof(draft.zone), "UTC");
    else calendarCopyText(draft.zone, sizeof(draft.zone), timing.start.zone.c_str());
    draft.until = calendarAddDays(date, 30);
    if (readProperty(object.lines, object.master, "RRULE", property)) {
        readRule(object.lines, property.value, master.start, draft);
        // The start always occurs, so the form shows its weekday as selected.
        if (draft.repeat == CalendarRepeat::Weekly) {
            draft.weekdays |= static_cast<uint8_t>(1U << calendarWeekday(draft.date));
        }
    }
    draft.editing = true;
    draft.partOfSeries = occurrencePicked;
    draft.scope = occurrencePicked ? CalendarEventScope::This : CalendarEventScope::All;
    return CalendarEditResult::Ok;
}

CalendarEditResult calendarPatchEventIcs(const std::string& ics, const char* uid, const char* localId,
                                         const CalendarEventDraft& original, const CalendarEventDraft& draft,
                                         const char* stamp, std::string& output) {
    Object object;
    if (!loadObject(ics, uid, object)) return CalendarEditResult::NotFound;
    Timing master;
    if (!readTiming(object.lines, object.master, master)) return CalendarEditResult::NotEditable;

    const bool thisOnly = object.series && draft.partOfSeries && draft.scope == CalendarEventScope::This;
    const bool titleChanged = strcmp(original.title, draft.title) != 0;
    const bool dateChanged = original.date != draft.date;
    const bool startChanged = original.startMinutes != draft.startMinutes;
    const bool endChanged = original.endMinutes != draft.endMinutes;
    const bool allDayChanged = original.allDay != draft.allDay;
    bool ruleChanged = !thisOnly &&
        (original.repeat != draft.repeat || original.interval != draft.interval ||
         original.weekdays != draft.weekdays || original.repeatEnd != draft.repeatEnd ||
         original.count != draft.count || original.until != draft.until);
    // The rule has to keep matching the start.
    if (!thisOnly && dateChanged && draft.repeat != CalendarRepeat::None &&
        draft.repeat != CalendarRepeat::Custom) {
        ruleChanged = true;
    }
    if (!thisOnly && allDayChanged && draft.repeatEnd == CalendarRepeatEnd::Until) ruleChanged = true;
    if (!titleChanged && !dateChanged && !startChanged && !endChanged && !allDayChanged && !ruleChanged) {
        output = ics;
        return CalendarEditResult::Ok;
    }
    if (!thisOnly && object.series) {
        const bool hasExceptions = !object.overrides.empty() ||
            findProperty(object.lines, object.master, "EXDATE") != std::string::npos;
        if (hasExceptions && (dateChanged || startChanged || allDayChanged)) {
            return CalendarEditResult::SeriesCannotMove;
        }
        if (hasExceptions && ruleChanged) return CalendarEditResult::SeriesRuleLocked;
        if (dateChanged && draft.repeat == CalendarRepeat::Custom) return CalendarEditResult::SeriesMoveUnsupported;
        if (dateChanged && draft.repeat == CalendarRepeat::Weekly && original.repeat == CalendarRepeat::Weekly &&
            original.interval > 1 && draft.interval > 1) {
            // An interval skips whole weeks, so all days have to cross the start of the week together.
            const int shift = daysBetween(original.date, draft.date);
            int crossed = 0;
            bool first = true;
            for (int day = 0; day < 7; ++day) {
                if ((original.weekdays & (1U << day)) == 0) continue;
                const int moved = day + shift;
                const int weeks = moved >= 0 ? moved / 7 : -((-moved + 6) / 7);
                if (!first && weeks != crossed) return CalendarEditResult::SeriesMoveUnsupported;
                crossed = weeks;
                first = false;
            }
        }
        // The UNTIL of a rule has to be a date for an all-day event and a date-time for others.
        Property customRule;
        if (allDayChanged && draft.repeat == CalendarRepeat::Custom &&
            readProperty(object.lines, object.master, "RRULE", customRule) && !untilOf(customRule.value).empty()) {
            return CalendarEditResult::NotEditable;
        }
    }

    Component target = object.master;
    bool newOverride = false;
    Occurrence occurrence;
    if (thisOnly) {
        if (!findOccurrence(object, localId, master, occurrence)) return CalendarEditResult::NotFound;
        if (occurrence.isOverride) {
            target = occurrence.override;
        } else {
            target = addOverride(object, occurrence);
            newOverride = true;
        }
    }

    Timing current;
    if (!readTiming(object.lines, target, current)) return CalendarEditResult::NotEditable;
    if (newOverride) {
        // The copy still has the times of the first occurrence.
        const int shift = daysBetween(current.start.date, occurrence.start.date);
        current.start.date = calendarAddDays(current.start.date, shift);
        current.end.date = calendarAddDays(current.end.date, shift);
        setProperty(object, target, "DTSTART", current.start.params, formatTime(current.start));
        if (current.hasEnd) setProperty(object, target, "DTEND", current.end.params, formatTime(current.end));
    }

    Timing next = current;
    if (dateChanged) {
        int delta = daysBetween(original.date, draft.date);
        if (!thisOnly && object.series && draft.repeat == original.repeat &&
            (draft.repeat == CalendarRepeat::Monthly || draft.repeat == CalendarRepeat::Yearly)) {
            CalendarDate start = next.start.date;
            if (!moveSeriesStart(original.date, draft.date, draft.repeat, start)) {
                return CalendarEditResult::SeriesMoveUnsupported;
            }
            delta = daysBetween(next.start.date, start);
        }
        next.start.date = calendarAddDays(next.start.date, delta);
        next.end.date = calendarAddDays(next.end.date, delta);
    }
    if (!thisOnly && object.series && ruleChanged && draft.repeat == CalendarRepeat::None) {
        // The remaining event is on the date that the form shows.
        const int delta = daysBetween(next.start.date, draft.date);
        next.start.date = calendarAddDays(next.start.date, delta);
        next.end.date = calendarAddDays(next.end.date, delta);
    }
    if (allDayChanged) {
        next.start.allDay = next.end.allDay = draft.allDay;
        next.start.utc = next.end.utc = false;
        next.start.zone.clear();
        next.start.seconds = next.end.seconds = "00";
        next.start.params = next.end.params = draft.allDay ? ";VALUE=DATE" : "";
        next.start.minutes = draft.allDay ? 0 : draft.startMinutes;
        next.end.minutes = draft.allDay ? 0 : draft.endMinutes;
        next.end.date = calendarAddDays(next.start.date, draft.endDayOffset + (draft.allDay ? 1 : 0));
    } else {
        if (startChanged) {
            next.start.minutes = draft.startMinutes;
            next.start.seconds = "00";
        }
        if (endChanged) {
            next.end.minutes = draft.endMinutes;
            next.end.seconds = "00";
        }
        if (!next.start.allDay && draft.endDayOffset != original.endDayOffset) {
            next.end.date = calendarAddDays(next.start.date, draft.endDayOffset);
        }
    }
    const bool timesEdited = startChanged || endChanged || allDayChanged;
    if (timesEdited && !next.start.allDay) {
        if (next.end.zone == next.start.zone && next.end.utc == next.start.utc) {
            const int days = daysBetween(next.start.date, next.end.date);
            if (days * 24 * 60 + next.end.minutes <= next.start.minutes) return CalendarEditResult::EndBeforeStart;
        } else {
            int64_t startInstant = 0;
            int64_t endInstant = 0;
            if (!instantOf(object.lines, next.start, startInstant) || !instantOf(object.lines, next.end, endInstant)) {
                return CalendarEditResult::ZoneUnsupported;
            }
            if (endInstant <= startInstant) return CalendarEditResult::EndBeforeStart;
        }
    }

    // Changed occurrences that still have the title of the series are renamed with it. This comes first, as
    // inserting a line into the series' event would move the lines of the occurrences.
    Property seriesTitle;
    if (titleChanged && !thisOnly && readProperty(object.lines, object.master, "SUMMARY", seriesTitle)) {
        std::string summary;
        calendarAppendIcsText(summary, draft.title);
        for (Component& component : object.overrides) {
            Property own;
            if (readProperty(object.lines, component, "SUMMARY", own) && own.value == seriesTitle.value) {
                setProperty(object, component, "SUMMARY", "", summary);
            }
        }
    }

    if (allDayChanged || formatTime(next.start) != formatTime(current.start)) {
        setProperty(object, target, "DTSTART", next.start.params, formatTime(next.start));
    }
    const bool endMoved = allDayChanged || formatTime(next.end) != formatTime(current.end);
    // A DURATION still holds after a move to another date.
    if (current.hasEnd ? endMoved : timesEdited) {
        removeProperty(object, target, "DURATION");
        setProperty(object, target, "DTEND", next.end.params, formatTime(next.end));
    }
    if (titleChanged) {
        std::string summary;
        calendarAppendIcsText(summary, draft.title);
        setProperty(object, target, "SUMMARY", "", summary);
    }
    if (ruleChanged && draft.repeat == CalendarRepeat::None) {
        removeProperty(object, target, "RRULE");
    } else if (ruleChanged && draft.repeat != CalendarRepeat::Custom) {
        if (draft.repeatEnd == CalendarRepeatEnd::Until && isBefore(draft.until, next.start.date)) {
            return CalendarEditResult::UntilBeforeStart;
        }
        CalendarEventDraft rule = draft;
        rule.date = next.start.date;
        std::string until;
        Property existing;
        if (draft.repeatEnd == CalendarRepeatEnd::Until && original.repeatEnd == CalendarRepeatEnd::Until &&
            draft.until == original.until && !dateChanged && !allDayChanged &&
            readProperty(object.lines, target, "RRULE", existing)) {
            until = untilOf(existing.value);
        }
        const bool keepUntil = !until.empty();
        if (draft.repeatEnd == CalendarRepeatEnd::Until && !keepUntil &&
            !untilValue(object.lines, draft, next.start, until)) {
            return CalendarEditResult::ZoneUnsupported;
        }
        std::string value = calendarRepeatRule(rule, until);
        if (keepUntil && startChanged) shiftUntil(value, next.start.minutes - current.start.minutes);
        setProperty(object, target, "RRULE", "", value);
    } else if (!thisOnly && startChanged && !next.start.allDay) {
        Property property;
        if (readProperty(object.lines, target, "RRULE", property)) {
            shiftUntil(property.value, next.start.minutes - current.start.minutes);
            setProperty(object, target, "RRULE", property.params, property.value);
        }
    }

    setProperty(object, target, "DTSTAMP", "", stamp);
    Property property;
    if (readProperty(object.lines, target, "LAST-MODIFIED", property)) {
        setProperty(object, target, "LAST-MODIFIED", "", stamp);
    }
    const int sequence = readProperty(object.lines, target, "SEQUENCE", property) ? atoi(property.value.c_str()) : 0;
    setProperty(object, target, "SEQUENCE", "", std::to_string(sequence + 1));

    output.clear();
    for (const std::string& line : object.lines) calendarAppendIcsLine(output, line);
    return CalendarEditResult::Ok;
}
