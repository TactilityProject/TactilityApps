#pragma once

#include "CalendarData.h"
#include "CalendarDate.h"

#include <lvgl.h>

#include <vector>

// A day of the month grid or the week strip. The button holds its date.
lv_obj_t* dayButtonCreate(lv_obj_t* parent, lv_event_cb_t onClicked, void* userData);
// Sets the date, the number and the event dot. The dot is placed under the number, or beside it when compact.
void dayButtonSet(lv_obj_t* button, const CalendarDate& date, const char* text,
                  const std::vector<CalendarEvent>& events, bool compact);
void dayButtonSetState(lv_obj_t* button, const CalendarDate& selected, const CalendarDate& today);
CalendarDate dayButtonDate(lv_obj_t* button);
