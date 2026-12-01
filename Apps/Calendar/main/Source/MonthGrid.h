#pragma once

#include "CalendarData.h"
#include "CalendarDate.h"

#include <lvgl.h>

#include <vector>

struct MonthGrid {
    lv_obj_t* panel = nullptr;
    lv_obj_t* days = nullptr;
};

MonthGrid monthGridCreate(lv_obj_t* parent);
// Rebuilds the day buttons: don't call this from a click on one of them.
// onDayClicked receives the day button as the current target: see dayButtonDate().
void monthGridFill(const MonthGrid& grid, int year, int month, const std::vector<CalendarEvent>& events,
                   const CalendarDate& selected, const CalendarDate& today,
                   lv_event_cb_t onDayClicked, void* userData);
void monthGridSelect(const MonthGrid& grid, const CalendarDate& selected, const CalendarDate& today);
// Gives the selected day the focus within the grid, on devices without a touchscreen.
void monthGridFocusSelected(const MonthGrid& grid, const CalendarDate& selected);
