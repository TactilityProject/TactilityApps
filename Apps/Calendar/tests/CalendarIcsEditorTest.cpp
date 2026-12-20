// SPDX-License-Identifier: GPL-3.0-or-later
#include "CalendarIcsEditor.h"
#include "CalendarData.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

using Result = CalendarEditResult;

int failures = 0;

void expect(bool condition, const char* name, const std::string& detail) {
    printf("%s %s\n", condition ? "  ok  " : "  FAIL", name);
    if (!condition) {
        printf("%s\n", detail.c_str());
        ++failures;
    }
}

std::string zone(const char* id, const char* offset) {
    return std::string("BEGIN:VTIMEZONE\nTZID:") + id +
        "\nBEGIN:STANDARD\nDTSTART:19700101T000000\nTZOFFSETFROM:" + offset + "\nTZOFFSETTO:" + offset +
        "\nEND:STANDARD\nEND:VTIMEZONE\n";
}

std::string calendar(const std::string& zones, const std::string& properties) {
    return "BEGIN:VCALENDAR\nVERSION:2.0\n" + zones + "BEGIN:VEVENT\nUID:test\nSUMMARY:Test\n" + properties +
        "END:VEVENT\nEND:VCALENDAR\n";
}

struct Edit {
    std::string ics;
    const char* localId;
    CalendarEventDraft original {};
    CalendarEventDraft draft {};
    std::string output {};

    Edit(std::string object, const char* occurrence) : ics(std::move(object)), localId(occurrence) {
        if (calendarReadEventDraft(ics, "test", localId, original) != Result::Ok) {
            expect(false, "event can be read", ics);
        }
        draft = original;
        draft.scope = CalendarEventScope::All;
    }

    Result save() {
        return calendarPatchEventIcs(ics, "test", localId, original, draft, "20261217T120000Z", output);
    }

    bool wrote(const char* text) const { return output.find(text) != std::string::npos; }
};

void weekdays() {
    // Monday 7 Dec 2026, the Wednesday occurrence moved to Thursday.
    Edit edit(calendar("", "DTSTART:20261207T090000\nDTEND:20261207T100000\nRRULE:FREQ=WEEKLY;BYDAY=MO,WE\n"),
              "L20261209T090000");
    calendarMoveDraftDate(edit.draft, {2026, 12, 10});
    expect(edit.save() == Result::Ok && edit.wrote("BYDAY=TU,TH\r\n"), "moving a series rotates its weekdays",
           edit.output);

    Edit back(calendar("", "DTSTART:20261207T090000\nDTEND:20261207T100000\nRRULE:FREQ=WEEKLY;BYDAY=MO,WE\n"),
              "L20261209T090000");
    calendarMoveDraftDate(back.draft, {2026, 12, 12});
    calendarMoveDraftDate(back.draft, {2026, 12, 9});
    expect(back.draft.weekdays == back.original.weekdays, "moving there and back keeps the weekdays", "");

    Edit split(calendar("", "DTSTART:20261207T090000\nDTEND:20261207T100000\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,SU\n"),
               "L20261207T090000");
    calendarMoveDraftDate(split.draft, {2026, 12, 8});
    expect(split.save() == Result::SeriesMoveUnsupported, "a move that would regroup the weeks of an interval is refused",
           split.output);
}

void until() {
    const std::string newYork = calendar(zone("America/New_York", "-0500"),
        "DTSTART;TZID=America/New_York:20261201T090000\nDTEND;TZID=America/New_York:20261201T100000\n"
        "RRULE:FREQ=DAILY;UNTIL=20270101T045959Z\n");
    Edit west(newYork, "L20261201T090000");
    expect(west.original.until == CalendarDate {2026, 12, 31}, "UNTIL west of UTC is read as the local date", "");

    // One second before the occurrence on 31 December, which is on the next date in UTC.
    Edit evening(calendar(zone("America/New_York", "-0500"),
        "DTSTART;TZID=America/New_York:20261201T200000\nDTEND;TZID=America/New_York:20261201T210000\n"
        "RRULE:FREQ=DAILY;UNTIL=20270101T005959Z\n"), "L20261201T200000");
    expect(evening.original.until == CalendarDate {2026, 12, 30},
           "UNTIL just before an evening occurrence is read as the date before it", "");

    const std::string tokyo = calendar(zone("Asia/Tokyo", "+0900"),
        "DTSTART;TZID=Asia/Tokyo:20261201T080000\nDTEND;TZID=Asia/Tokyo:20261201T090000\n"
        "RRULE:FREQ=DAILY;UNTIL=20261230T230000Z\n");
    Edit east(tokyo, "L20261201T080000");
    expect(east.original.until == CalendarDate {2026, 12, 31}, "UNTIL east of UTC is read as the local date", "");
    east.draft.interval = 2;
    expect(east.save() == Result::Ok && east.wrote("UNTIL=20261230T230000Z"),
           "an end date that wasn't changed keeps its UNTIL", east.output);

    Edit moved(tokyo, "L20261201T080000");
    moved.draft.until = {2026, 12, 20};
    expect(moved.save() == Result::Ok && moved.wrote("UNTIL=20261219T230000Z"),
           "a new end date is written as the last occurrence in UTC", moved.output);

    Edit farEast(calendar(zone("Pacific/Kiritimati", "+1400"),
        "DTSTART;TZID=Pacific/Kiritimati:20261201T090000\nDTEND;TZID=Pacific/Kiritimati:20261201T100000\nRRULE:FREQ=DAILY\n"),
        "L20261201T090000");
    farEast.draft.repeatEnd = CalendarRepeatEnd::Until;
    farEast.draft.until = {2026, 12, 20};
    expect(farEast.save() == Result::Ok && farEast.wrote("UNTIL=20261219T190000Z"),
           "a new end date works with an offset above 12 hours", farEast.output);

    // Written as the start plus 12 hours.
    Edit older(calendar(zone("Asia/Tokyo", "+0900"),
        "DTSTART;TZID=Asia/Tokyo:20261201T180000\nDTEND;TZID=Asia/Tokyo:20261201T190000\n"
        "RRULE:FREQ=DAILY;UNTIL=20261221T060000Z\n"), "L20261201T180000");
    expect(older.original.until == CalendarDate {2026, 12, 20}, "an UNTIL half a day after the start is still read", "");

    const std::string unknown = calendar("",
        "DTSTART;TZID=Nowhere:20261201T090000\nDTEND;TZID=Nowhere:20261201T100000\n"
        "RRULE:FREQ=DAILY;UNTIL=20261231T120000Z\n");
    Edit kept(unknown, "L20261201T090000");
    kept.draft.interval = 2;
    expect(kept.save() == Result::Ok && kept.wrote("UNTIL=20261231T120000Z"),
           "an unknown zone keeps an UNTIL that wasn't changed", kept.output);
    Edit refused(unknown, "L20261201T090000");
    refused.draft.until = {2026, 12, 20};
    expect(refused.save() == Result::ZoneUnsupported, "an unknown zone refuses a new end date", refused.output);
}

void daylightSaving() {
    const std::string newYork =
        "BEGIN:VTIMEZONE\nTZID:America/New_York\n"
        "BEGIN:DAYLIGHT\nDTSTART:20070311T020000\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=2SU\n"
        "TZOFFSETFROM:-0500\nTZOFFSETTO:-0400\nEND:DAYLIGHT\n"
        "BEGIN:STANDARD\nDTSTART:20071104T020000\nRRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU\n"
        "TZOFFSETFROM:-0400\nTZOFFSETTO:-0500\nEND:STANDARD\nEND:VTIMEZONE\n";
    const std::string times =
        "DTSTART;TZID=America/New_York:20261001T090000\nDTEND;TZID=America/New_York:20261001T100000\n";
    Edit edit(calendar(newYork, times + "RRULE:FREQ=DAILY\n"), "L20261001T090000");
    edit.draft.repeatEnd = CalendarRepeatEnd::Until;
    edit.draft.until = {2026, 11, 30};
    expect(edit.save() == Result::Ok && edit.wrote("UNTIL=20261130T140000Z"),
           "UNTIL uses the offset on the last date, not on the start", edit.output);

    Edit again(edit.output, "L20261001T090000");
    expect(again.original.until == CalendarDate {2026, 11, 30}, "that UNTIL is read back as the same date", "");

    std::string data = edit.output;
    const std::string response =
        "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\">"
        "<d:response><d:href>/test.ics</d:href><d:propstat><d:prop><c:calendar-data>" + data +
        "</c:calendar-data></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response></d:multistatus>";
    std::vector<CalendarEvent> events;
    calendarParseResponse(response, events);
    std::vector<CalendarEvent> last;
    calendarExpandEventsForDateRange(events, "2026-11-30", "2026-12-01", last);
    std::vector<CalendarEvent> after;
    calendarExpandEventsForDateRange(events, "2026-12-01", "2026-12-02", after);
    expect(last.size() == 1 && after.empty(), "the app shows the occurrence on UNTIL and none after it",
           std::to_string(events.size()) + " parsed, " + std::to_string(last.size()) + " on the last date, " +
           std::to_string(after.size()) + " after");
}

void midnight() {
    const std::string late = calendar("", "DTSTART:20261217T220000\nDTEND:20261218T000000\n");
    Edit shorter(late, "");
    shorter.draft.endMinutes = 23 * 60 + 30;
    calendarUpdateDraftEndDay(shorter.draft, shorter.original);
    expect(shorter.save() == Result::Ok && shorter.wrote("DTEND:20261217T233000"),
           "an event ending at midnight can be shortened", shorter.output);

    Edit longer(late, "");
    longer.draft.endMinutes = 60;
    calendarUpdateDraftEndDay(longer.draft, longer.original);
    expect(longer.save() == Result::Ok && longer.wrote("DTEND:20261218T010000"),
           "an event ending at midnight can be extended", longer.output);

    Edit day(calendar("", "DTSTART:20261217T090000\nDTEND:20261217T100000\n"), "");
    day.draft.endMinutes = 8 * 60;
    calendarUpdateDraftEndDay(day.draft, day.original);
    expect(day.save() == Result::EndBeforeStart, "a same-day event doesn't become an overnight one", day.output);
}

void repeatNone() {
    Edit edit(calendar("", "DTSTART:20240110T090000\nDTEND:20240110T100000\nRRULE:FREQ=DAILY\n"), "L20261217T090000");
    edit.draft.repeat = CalendarRepeat::None;
    expect(edit.save() == Result::Ok && edit.wrote("DTSTART:20261217T090000") &&
           edit.wrote("DTEND:20261217T100000") && !edit.wrote("RRULE"),
           "repeat None keeps the date that the form shows", edit.output);
}

void mixedZones() {
    const std::string event = calendar(zone("Europe/Test", "+0100"),
        "DTSTART:20261217T100000Z\nDTEND;TZID=Europe/Test:20261217T120000\n");
    Edit invalid(event, "");
    invalid.draft.startMinutes = 11 * 60 + 30;
    expect(invalid.save() == Result::EndBeforeStart, "a start after an end in another zone is refused", invalid.output);

    Edit valid(event, "");
    valid.draft.startMinutes = 10 * 60 + 30;
    expect(valid.save() == Result::Ok, "a start before an end in another zone is saved", valid.output);

    Edit unknown(calendar("", "DTSTART:20261217T100000Z\nDTEND;TZID=Nowhere:20261217T120000\n"), "");
    unknown.draft.startMinutes = 10 * 60 + 30;
    expect(unknown.save() == Result::ZoneUnsupported, "times are refused when a zone is unknown", unknown.output);
}

void exceptions() {
    const std::string series = calendar("",
        "DTSTART:20261207T090000\nDTEND:20261207T100000\nRRULE:FREQ=DAILY;UNTIL=20261231T235959\nEXDATE:20261210T090000\n");
    Edit rule(series, "L20261208T090000");
    rule.draft.until = {2026, 12, 20};
    expect(rule.save() == Result::SeriesRuleLocked, "a rule change with exceptions has its own result", rule.output);

    Edit move(series, "L20261208T090000");
    move.draft.startMinutes = 8 * 60;
    expect(move.save() == Result::SeriesCannotMove, "a move with exceptions is refused as a move", move.output);
}

void monthsAndYears() {
    const std::string monthly = calendar("",
        "DTSTART:20260110T090000\nDTEND:20260111T100000\nRRULE:FREQ=MONTHLY\n");
    Edit month(monthly, "L20260210T090000");
    calendarMoveDraftDate(month.draft, {2026, 3, 10});
    expect(month.save() == Result::Ok && month.wrote("DTSTART:20260210T090000") && month.wrote("DTEND:20260211T100000"),
           "moving a monthly series to another month keeps the picked day", month.output);

    Edit day(monthly, "L20260210T090000");
    calendarMoveDraftDate(day.draft, {2026, 2, 12});
    expect(day.save() == Result::Ok && day.wrote("DTSTART:20260112T090000"),
           "moving a monthly series within the month moves its start by the same days", day.output);

    Edit missing(calendar("", "DTSTART:20260210T090000\nDTEND:20260210T100000\nRRULE:FREQ=MONTHLY\n"),
                 "L20260310T090000");
    calendarMoveDraftDate(missing.draft, {2026, 3, 31});
    expect(missing.save() == Result::SeriesMoveUnsupported,
           "a monthly series can't move to a day that its first month doesn't have", missing.output);

    const std::string yearly = calendar("",
        "DTSTART:20230110T090000\nDTEND:20230110T100000\nRRULE:FREQ=YEARLY\n");
    Edit year(yearly, "L20240110T090000");
    calendarMoveDraftDate(year.draft, {2024, 3, 10});
    expect(year.save() == Result::Ok && year.wrote("DTSTART:20230310T090000"),
           "moving a yearly series across a leap day keeps the picked date", year.output);

    Edit leap(yearly, "L20240110T090000");
    calendarMoveDraftDate(leap.draft, {2024, 2, 29});
    expect(leap.save() == Result::SeriesMoveUnsupported,
           "a yearly series can't move to a leap day that its first year doesn't have", leap.output);
}

} // namespace

int main() {
    weekdays();
    until();
    daylightSaving();
    midnight();
    repeatNone();
    mixedZones();
    exceptions();
    monthsAndYears();
    printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
