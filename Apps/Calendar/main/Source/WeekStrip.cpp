#include "WeekStrip.h"

#include "DayButton.h"

#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>

#include <cstdio>

lv_obj_t* weekStripCreate(lv_obj_t* parent, lv_event_cb_t onDayPressed, lv_event_cb_t onDayClicked, void* userData) {
    lv_obj_t* strip = lv_obj_create(parent);
    lv_obj_remove_style_all(strip);
    lv_obj_set_width(strip, LV_PCT(100));
    // Weekday, number and dot.
    lv_obj_set_height(strip, static_cast<int32_t>(lvgl_get_text_font_height(FONT_SIZE_SMALL)) * 2 + 20);
    lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(strip, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_column(strip, 2, LV_PART_MAIN);
    lv_obj_set_scrollable(strip, false);

    // The buttons are updated in place, so that a swipe doesn't delete the object that it started on.
    for (int weekday = 0; weekday < 7; ++weekday) {
        lv_obj_t* button = dayButtonCreate(strip, onDayClicked, userData);
        lv_obj_add_event_cb(button, onDayPressed, LV_EVENT_PRESSED, userData);
        lv_obj_set_width(button, 0);
        lv_obj_set_flex_grow(button, 1);
        lv_obj_set_height(button, LV_PCT(100));
        lv_obj_set_style_text_font(button, lvgl_get_text_font(FONT_SIZE_SMALL), LV_PART_MAIN);
    }
    lvgl_grid_navigation_add(strip);
    return strip;
}

void weekStripFill(lv_obj_t* strip, const std::vector<CalendarEvent>& events,
                   const CalendarDate& selected, const CalendarDate& today) {
    const CalendarDate monday = calendarAddDays(selected, -calendarWeekday(selected));
    for (int weekday = 0; weekday < 7; ++weekday) {
        lv_obj_t* button = lv_obj_get_child(strip, weekday);
        const CalendarDate date = calendarAddDays(monday, weekday);
        char text[32] {};
        snprintf(text, sizeof(text), "%s\n%d", calendarWeekdayName(weekday), date.day);
        dayButtonSet(button, date, text, events, false);
        dayButtonSetState(button, selected, today);
    }
}
