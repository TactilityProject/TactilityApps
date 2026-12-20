#pragma once

#include "CalendarData.h"
#include "CalendarDate.h"

#include <lvgl.h>

#include <tactility/std/vector.hpp>
#include <vector>

// What names the event of a row. It is copied, because the rows outlive the lists they are made from.
struct CalendarEventRef {
    char uid[256] {};
    char localId[20] {};
    char startDate[11] {};
    // 0 when the timing of the event can't be resolved.
    int64_t startTime = 0;
};

lv_obj_t* eventListCreate(lv_obj_t* parent);
void eventListAddMessage(lv_obj_t* list, const char* message);
// Appends the events grouped by day. Events that started before firstDay are listed under it.
// refs gets one entry per row. onClicked gets userData, and the row holds the index of its entry.
void eventListAddEvents(lv_obj_t* list, const std::vector<CalendarEvent>& events,
                        const CalendarDate& firstDay, const CalendarDate& today,
                        tt::std::vector<CalendarEventRef>& refs, lv_event_cb_t onClicked, void* userData);
// The index in refs of a clicked row.
size_t eventListRowIndex(const lv_obj_t* row);
