#include "DayButton.h"

#include <lvgl/theme.h>

#include <cstdint>

namespace {

constexpr int DOT_SIZE = 4;

} // namespace

lv_obj_t* dayButtonCreate(lv_obj_t* parent, lv_event_cb_t onClicked, void* userData) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
    // The theme's minimum button size does not fit seven days in a row.
    lv_obj_set_style_min_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_min_height(button, 0, LV_PART_MAIN);
    // The theme's margin for the focus outline would widen the cells.
    lv_obj_set_style_margin_all(button, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_gap(button, 1, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(button, onClicked, LV_EVENT_CLICKED, userData);
    lv_label_create(button);
    lv_obj_t* dot = lv_obj_create(button);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, DOT_SIZE, DOT_SIZE);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_clickable(dot, false);
    return button;
}

void dayButtonSet(lv_obj_t* button, const CalendarDate& date, const char* text,
                  const std::vector<CalendarEvent>& events, bool compact) {
    const intptr_t packed = date.year * 10000 + date.month * 100 + date.day;
    lv_obj_set_user_data(button, reinterpret_cast<void*>(packed));
    lv_obj_set_flex_flow(button, compact ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(button, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* label = lv_obj_get_child(button, 0);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    char key[11] {};
    calendarDateKey(date, key);
    bool hasEvent = false;
    for (size_t i = 0; i < events.size() && !hasEvent; ++i) {
        hasEvent = calendarEventOverlapsDay(events[i], key);
    }
    // Transparent rather than hidden, so that numbers don't move between days.
    lv_obj_set_style_bg_opa(lv_obj_get_child(button, 1), hasEvent ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
}

void dayButtonSetState(lv_obj_t* button, const CalendarDate& selected, const CalendarDate& today) {
    const CalendarDate date = dayButtonDate(button);
    const bool isSelected = date == selected;
    const lv_color_t text = lv_obj_get_style_text_color(lv_obj_get_parent(button), LV_PART_MAIN);
    const bool mono = lvgl_theme_is_mono();
    const lv_color_t accent = mono ? text : lv_theme_get_color_primary(button);
    // Dark text on all but dark accents: black reads better than white from about this brightness on.
    const bool darkText = (accent.red * 299 + accent.green * 587 + accent.blue * 114) / 1000 > 100;
    const lv_color_t foreground = isSelected ? (darkText ? lv_color_black() : lv_color_white()) : text;

    lv_obj_set_style_bg_color(button, accent, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, isSelected ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, accent, LV_PART_MAIN);
    lv_obj_set_style_border_width(button, date == today && !isSelected ? 1 : 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(lv_obj_get_child(button, 0), foreground, LV_PART_MAIN);
    lv_obj_set_style_bg_color(lv_obj_get_child(button, 1), foreground, LV_PART_MAIN);
}

CalendarDate dayButtonDate(lv_obj_t* button) {
    const int packed = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(button)));
    return {packed / 10000, packed / 100 % 100, packed % 100};
}
