#pragma once

#include "CalendarData.h"
#include "CalendarDate.h"

#include <lvgl.h>

#include <vector>

// The callbacks receive the day button as the current target: see dayButtonDate().
// A swipe ends in a click too: compare the position with that of the press.
lv_obj_t* weekStripCreate(lv_obj_t* parent, lv_event_cb_t onDayPressed, lv_event_cb_t onDayClicked, void* userData);
// Shows the Monday to Sunday week of the selected day.
void weekStripFill(lv_obj_t* strip, const std::vector<CalendarEvent>& events,
                   const CalendarDate& selected, const CalendarDate& today);
