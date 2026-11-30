#pragma once

#include <cstddef>
#include <string>

struct CalendarDate {
    int year = 0;
    int month = 0;
    int day = 0;

    bool operator==(const CalendarDate& other) const {
        return year == other.year && month == other.month && day == other.day;
    }
    bool operator!=(const CalendarDate& other) const { return !(*this == other); }
};

CalendarDate calendarToday();
CalendarDate calendarAddDays(const CalendarDate& date, int days);
// Keeps the day of the month where the target month has it.
CalendarDate calendarAddMonths(const CalendarDate& date, int months);
// 0 is Monday.
int calendarWeekday(const CalendarDate& date);
int calendarDaysInMonth(int year, int month);
// "YYYY-MM-DD"
void calendarDateKey(const CalendarDate& date, char (&key)[11]);

const char* calendarWeekdayName(int weekday);
// "Mon 30 Nov", prefixed with "Today" or "Tomorrow" where that applies.
std::string calendarDayLabel(const CalendarDate& date, const CalendarDate& today);
// "Nov 2026"
std::string calendarMonthLabel(int year, int month);
