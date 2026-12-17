// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CalendarIcsWriter.h"

#include <string>

enum class CalendarEditResult {
    Ok,
    // The object doesn't have the event or the occurrence.
    NotFound,
    // The event uses something that the form would damage.
    NotEditable,
    // Moving the series would leave its changed or removed occurrences behind.
    SeriesCannotMove,
    // The repeat settings of a series with changed or removed occurrences can't change.
    SeriesRuleLocked,
    // The repeat rule can't express the series after the move.
    SeriesMoveUnsupported,
    // The change needs the UTC offset of a time zone that the object doesn't describe in a supported way.
    ZoneUnsupported,
    EndBeforeStart,
    // The date that the repeat ends on is before the start.
    UntilBeforeStart,
};

// Whether the object holds an event with exactly this UID.
bool calendarIcsHasUid(const std::string& ics, const char* uid);

// Fills the draft from the event in the object. localId is CalendarEvent::recurrenceLocalId of the
// occurrence that was picked. It only matters for a repeating event.
CalendarEditResult calendarReadEventDraft(const std::string& ics, const char* uid, const char* localId,
                                          CalendarEventDraft& draft);

// Writes the object with what differs between original and draft. All other lines stay as they are.
// output equals ics when nothing differs.
CalendarEditResult calendarPatchEventIcs(const std::string& ics, const char* uid, const char* localId,
                                         const CalendarEventDraft& original, const CalendarEventDraft& draft,
                                         const char* stamp, std::string& output);
