#pragma once

#include "CalendarData.h"
#include "CalendarDate.h"

#include <lvgl.h>

#include <vector>

lv_obj_t* eventListCreate(lv_obj_t* parent);
void eventListAddMessage(lv_obj_t* list, const char* message);
// Appends the events grouped by day. Events that started before firstDay are listed under it.
void eventListAddEvents(lv_obj_t* list, const std::vector<CalendarEvent>& events,
                        const CalendarDate& firstDay, const CalendarDate& today);
