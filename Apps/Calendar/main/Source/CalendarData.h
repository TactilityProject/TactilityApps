#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The UTC offset in seconds of a local time, from the VTIMEZONE of tzid. unfolded holds one content line per '\n'.
// false when the zone is missing or uses rules that aren't supported.
bool calendarIcsZoneOffset(const std::string& unfolded, const std::string& tzid,
                           int year, int month, int day, int minutes, int& offset);

struct CalendarTimeZoneTransition {
    char start[16] {};
    int32_t offsetFrom = 0;
    int32_t offsetTo = 0;
    int8_t recurrenceMonth = 0;
    int8_t recurrenceMonthDay = 0;
    int8_t recurrenceWeekday = -1;
    int8_t recurrenceOrdinal = 0;
    bool repeatsYearly = false;
};

struct CalendarEvent {
    char uid[256] {};
    char occurrenceId[40] {};
    char startDate[11] {};
    char endDateExclusive[11] {};
    char start[48] {};
    char summary[112] {};
    char timingStart[17] {};
    char timingEnd[17] {};
    char timingDuration[40] {};
    char timingOccurrenceStart[17] {};
    // Offset at the original DTEND when it uses a different time zone.
    int32_t timingEndOffset = 0;
    bool timingEndOffsetValid = false;
    char recurrenceRule[192] {};
    char recurrenceLocalId[20] {};
    char recurrenceTimeZone[96] {};
    char excludedDates[128] {};
    CalendarTimeZoneTransition timeZoneTransitions[4] {};
    uint8_t timeZoneTransitionCount = 0;
    bool recurrenceOverride = false;
    bool recurrenceThisAndFuture = false;
    bool cancelled = false;
    bool recurrenceUnsupported = false;
    bool excludedDatesIncomplete = false;
    bool timeZoneTransitionsIncomplete = false;
    bool timingIncomplete = false;
};

bool calendarFormatDateKey(char* output, std::size_t size, int year, int month, int day);
bool calendarEventOverlapsDay(const CalendarEvent& event, const char* date);
// Parses a CalDAV multistatus reply while it arrives. Only the entry that is being received is
// buffered, so the size of the reply doesn't matter: the number of events does.
class CalendarResponseParser {
public:
    enum class Error { None, Invalid, EntryTooLarge, OutOfMemory };
    // Returns false when there is no memory to grow the event list to this many bytes.
    using MemoryCheck = bool (*)(std::size_t bytes);

    // keepFrom ("YYYY-MM-DD") drops events that don't repeat and ended before that day.
    explicit CalendarResponseParser(std::vector<CalendarEvent>& events, const char* keepFrom = nullptr,
                                    MemoryCheck hasMemory = nullptr);
    // Returns false after an error: later data is ignored.
    bool feed(const char* data, std::size_t length);
    // Returns whether the reply was complete and all of it was loaded.
    bool finish();
    Error error() const { return failure; }

private:
    enum class State { BeforeRoot, InRoot, Done };

    void process();
    bool append(const std::vector<CalendarEvent>& parsed);

    std::vector<CalendarEvent>& events;
    char keepFrom[11] {};
    MemoryCheck hasMemory;
    std::string buffer;
    std::string rootName;
    std::size_t searchFrom = 0;
    std::size_t loaded = 0;
    std::size_t collections = 0;
    State state = State::BeforeRoot;
    Error failure = Error::None;
};

bool calendarParseResponse(const std::string& xml, std::vector<CalendarEvent>& events);

// A calendar object as the server stores it.
struct CalendarObject {
    std::string href;
    std::string etag;
    std::string ics;
};
// Moves the next complete entry of a partly received multistatus reply into a reply of its own.
// Returns false while no entry is complete.
bool calendarTakeResponse(std::string& buffer, std::string& reply);
// The objects of a CalDAV multistatus reply. Returns false when the reply can't be read.
bool calendarParseObjects(const std::string& xml, std::vector<CalendarObject>& objects);
bool calendarExpandEventsForMonth(const std::vector<CalendarEvent>& events,
                                 int year, int month,
                                 std::vector<CalendarEvent>& monthEvents);
bool calendarExpandEventsForDateRange(const std::vector<CalendarEvent>& events,
                                     const char* startDate, const char* endDateExclusive,
                                     std::vector<CalendarEvent>& rangeEvents);
// The instant the event starts at. Returns false when its timing can't be resolved.
bool calendarEventStartTime(const CalendarEvent& event, int64_t& start);
// The local id in the object's events of an occurrence from another list, which is named by localId and the day
// it starts. A list that the server expanded names occurrences in UTC, so the instant counts too.
bool calendarFindOccurrence(const std::vector<CalendarEvent>& events, const char* startDate, const char* localId,
                            int64_t startTime, char (&foundLocalId)[20]);
bool calendarExpandEventsForInterval(const std::vector<CalendarEvent>& events,
                                    int64_t start, int64_t end,
                                    std::vector<CalendarEvent>& intervalEvents,
                                    int64_t* nextChange = nullptr);
