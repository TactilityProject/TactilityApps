#include "CalendarDate.h"

#include "CalendarData.h"

#include <AppLocalisation.h>

#include <algorithm>
#include <ctime>

namespace {

constexpr const char* WEEKDAYS[] = {
    tr_noop("Mon"), tr_noop("Tue"), tr_noop("Wed"), tr_noop("Thu"),
    tr_noop("Fri"), tr_noop("Sat"), tr_noop("Sun")
};

constexpr const char* MONTHS[] = {
    tr_noop("Jan"), tr_noop("Feb"), tr_noop("Mar"), tr_noop("Apr"), tr_noop("May"), tr_noop("Jun"),
    tr_noop("Jul"), tr_noop("Aug"), tr_noop("Sep"), tr_noop("Oct"), tr_noop("Nov"), tr_noop("Dec")
};

// Noon avoids day changes caused by daylight saving time.
tm toTm(int year, int month, int day) {
    tm value {};
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_hour = 12;
    value.tm_isdst = -1;
    mktime(&value);
    return value;
}

CalendarDate fromTm(const tm& value) {
    return {value.tm_year + 1900, value.tm_mon + 1, value.tm_mday};
}

// Translations choose the order, so the placeholders are named instead of printf arguments.
void replace(std::string& text, const char* placeholder, const std::string& value) {
    const size_t position = text.find(placeholder);
    if (position != std::string::npos) {
        text.replace(position, std::char_traits<char>::length(placeholder), value);
    }
}

} // namespace

CalendarDate calendarToday() {
    const time_t now = time(nullptr);
    tm local {};
    localtime_r(&now, &local);
    return fromTm(local);
}

CalendarDate calendarAddDays(const CalendarDate& date, int days) {
    return fromTm(toTm(date.year, date.month, date.day + days));
}

CalendarDate calendarAddMonths(const CalendarDate& date, int months) {
    const CalendarDate first = fromTm(toTm(date.year, date.month + months, 1));
    return {first.year, first.month, std::min(date.day, calendarDaysInMonth(first.year, first.month))};
}

int calendarWeekday(const CalendarDate& date) {
    return (toTm(date.year, date.month, date.day).tm_wday + 6) % 7;
}

int calendarDaysInMonth(int year, int month) {
    return toTm(year, month + 1, 0).tm_mday;
}

void calendarDateKey(const CalendarDate& date, char (&key)[11]) {
    if (!calendarFormatDateKey(key, sizeof(key), date.year, date.month, date.day)) key[0] = '\0';
}

const char* calendarWeekdayName(int weekday) {
    return tr(WEEKDAYS[weekday]);
}

std::string calendarDayLabel(const CalendarDate& date, const CalendarDate& today) {
    std::string text = tr("{weekday} {day} {month}");
    replace(text, "{weekday}", calendarWeekdayName(calendarWeekday(date)));
    replace(text, "{day}", std::to_string(date.day));
    replace(text, "{month}", tr(MONTHS[date.month - 1]));
    const char* prefix = date == today ? tr("Today, {date}")
        : date == calendarAddDays(today, 1) ? tr("Tomorrow, {date}") : nullptr;
    if (prefix == nullptr) return text;
    std::string prefixed = prefix;
    replace(prefixed, "{date}", text);
    return prefixed;
}

std::string calendarMonthLabel(int year, int month) {
    std::string text = tr("{month} {year}");
    replace(text, "{month}", tr(MONTHS[month - 1]));
    replace(text, "{year}", std::to_string(year));
    return text;
}
