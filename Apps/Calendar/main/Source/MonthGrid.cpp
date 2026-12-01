#include "MonthGrid.h"

#include "DayButton.h"

#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>

#include <cstdio>

namespace {

// 7 columns of 13% and 6 gaps fit in the width.
constexpr int CELL_WIDTH_PERCENT = 13;
constexpr int CELL_HEIGHT_PERCENT = 15;

lv_obj_t* createRow(lv_obj_t* parent) {
    lv_obj_t* row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_hor(row, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_column(row, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_row(row, 1, LV_PART_MAIN);
    lv_obj_set_scrollable(row, false);
    return row;
}

} // namespace

MonthGrid monthGridCreate(lv_obj_t* parent) {
    MonthGrid grid;
    grid.panel = lv_obj_create(parent);
    lv_obj_remove_style_all(grid.panel);
    lv_obj_set_flex_flow(grid.panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(grid.panel, false);

    lv_obj_t* header = createRow(grid.panel);
    lv_obj_set_height(header, LV_SIZE_CONTENT);
    for (int weekday = 0; weekday < 7; ++weekday) {
        lv_obj_t* label = lv_label_create(header);
        lv_label_set_text(label, calendarWeekdayName(weekday));
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_width(label, LV_PCT(CELL_WIDTH_PERCENT));
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), LV_PART_MAIN);
    }

    grid.days = createRow(grid.panel);
    lv_obj_set_flex_grow(grid.days, 1);
    // The focus outline of the group is on the day buttons.
    lvgl_grid_navigation_add(grid.days);
    return grid;
}

void monthGridFill(const MonthGrid& grid, int year, int month, const std::vector<CalendarEvent>& events,
                   const CalendarDate& selected, const CalendarDate& today,
                   lv_event_cb_t onDayClicked, void* userData) {
    lv_obj_clean(grid.days);
    lv_obj_update_layout(grid.panel);
    const int32_t cellHeight = lv_obj_get_content_height(grid.days) * CELL_HEIGHT_PERCENT / 100;
    const bool compact = cellHeight < static_cast<int32_t>(lvgl_get_text_font_height(FONT_SIZE_DEFAULT)) + 8;

    const int offset = calendarWeekday({year, month, 1});
    const int dayCount = calendarDaysInMonth(year, month);
    // A refresh must not take the focus away, e.g. from the toolbar's month buttons
    lv_group_t* group = lv_obj_get_group(grid.days);
    const bool focused = group != nullptr && lv_group_get_focused(group) == grid.days;
    for (int cell = 0; cell < offset + dayCount; ++cell) {
        const int day = cell - offset + 1;
        if (day < 1) {
            lv_obj_t* blank = lv_obj_create(grid.days);
            lv_obj_remove_style_all(blank);
            lv_obj_set_size(blank, LV_PCT(CELL_WIDTH_PERCENT), LV_PCT(CELL_HEIGHT_PERCENT));
            lv_obj_set_clickable(blank, false);
            continue;
        }
        lv_obj_t* button = dayButtonCreate(grid.days, onDayClicked, userData);
        lv_obj_set_size(button, LV_PCT(CELL_WIDTH_PERCENT), LV_PCT(CELL_HEIGHT_PERCENT));
        char text[12] {};
        snprintf(text, sizeof(text), "%d", day);
        const CalendarDate date {year, month, day};
        dayButtonSet(button, date, text, events, compact);
        dayButtonSetState(button, selected, today);
    }
    if (focused) monthGridFocusSelected(grid, selected);
}

void monthGridFocusSelected(const MonthGrid& grid, const CalendarDate& selected) {
    lv_obj_t* focus = nullptr;
    const uint32_t count = lv_obj_get_child_count(grid.days);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t* child = lv_obj_get_child(grid.days, static_cast<int32_t>(i));
        // Blank cells have no children.
        if (lv_obj_get_child_count(child) == 0) continue;
        if (focus == nullptr || dayButtonDate(child) == selected) focus = child;
    }
    if (focus != nullptr) lvgl_grid_navigation_focus_without_touch(grid.days, focus);
}

void monthGridSelect(const MonthGrid& grid, const CalendarDate& selected, const CalendarDate& today) {
    const uint32_t count = lv_obj_get_child_count(grid.days);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t* child = lv_obj_get_child(grid.days, static_cast<int32_t>(i));
        // Blank cells have no children.
        if (lv_obj_get_child_count(child) > 0) dayButtonSetState(child, selected, today);
    }
}
