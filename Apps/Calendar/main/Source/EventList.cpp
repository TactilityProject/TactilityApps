#include "EventList.h"

#include <AppLocalisation.h>

#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

struct Entry {
    char day[11];
    const CalendarEvent* event;
};

lv_obj_t* addLabel(lv_obj_t* parent, const char* text, LvglFontSize font) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(font), LV_PART_MAIN);
    return label;
}

lv_obj_t* addBox(lv_obj_t* parent, lv_flex_flow_t flow) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, flow);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_clickable(box, false);
    return box;
}

bool parseDayKey(const char* key, CalendarDate& date) {
    return sscanf(key, "%d-%d-%d", &date.year, &date.month, &date.day) == 3 &&
        date.month >= 1 && date.month <= 12;
}

void addHeader(lv_obj_t* list, const char* dayKey, const CalendarDate& today) {
    CalendarDate date;
    if (!parseDayKey(dayKey, date)) return;
    lv_obj_t* header = addLabel(list, calendarDayLabel(date, today).c_str(), FONT_SIZE_SMALL);
    lv_obj_set_width(header, LV_PCT(100));
    lv_obj_set_style_pad_top(header, 6, LV_PART_MAIN);
    lv_obj_set_style_text_color(header, lv_theme_get_color_primary(list), LV_PART_MAIN);
}

// CalendarEvent::start is "YYYY-MM-DD HH:MM[ zone]" or "YYYY-MM-DD (all day)".
lv_obj_t* addRow(lv_obj_t* list, const CalendarEvent& event, const char* listedDay, const CalendarDate& today) {
    const size_t length = strlen(event.start);
    char time[6] {};
    const char* zone = nullptr;
    if (length >= 16 && event.start[10] == ' ' && event.start[13] == ':') {
        memcpy(time, event.start + 11, 5);
        if (length > 17) zone = event.start + 17;
    }
    const bool allDay = strstr(event.start, "(all day)") != nullptr;

    lv_obj_t* row = addBox(list, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_style_pad_ver(row, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_column(row, 6, LV_PART_MAIN);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(row, lv_obj_get_style_text_color(list, LV_PART_MAIN), LV_PART_MAIN);
    lv_obj_set_style_border_opa(row, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(row, lv_theme_get_color_primary(list), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(row, lv_theme_get_color_primary(list), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_bg_opa(row, LV_OPA_30, LV_STATE_FOCUS_KEY);
    lv_obj_set_clickable(row, true);

    lv_obj_t* timeLabel = addLabel(row, allDay ? tr("all day") : time, FONT_SIZE_SMALL);
    // Wide enough for "00:00" and "all day", so that the titles line up.
    lv_obj_set_width(timeLabel, static_cast<int32_t>(lvgl_get_text_font_height(FONT_SIZE_SMALL)) * 7 / 2);

    lv_obj_t* texts = addBox(row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(texts, 1);
    lv_obj_set_width(addLabel(texts, event.summary, FONT_SIZE_DEFAULT), LV_PCT(100));
    // An event that is listed under a later day than it started on names its own date.
    std::string details;
    CalendarDate startDate;
    if (strcmp(event.startDate, listedDay) != 0 && parseDayKey(event.startDate, startDate)) {
        details = calendarDayLabel(startDate, today);
    }
    if (zone != nullptr) {
        if (!details.empty()) details += ", ";
        details += zone;
    }
    if (!details.empty()) {
        lv_obj_set_width(addLabel(texts, details.c_str(), FONT_SIZE_SMALL), LV_PCT(100));
    }
    return row;
}

} // namespace

lv_obj_t* eventListCreate(lv_obj_t* parent) {
    lv_obj_t* list = lv_obj_create(parent);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(list, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_gap(list, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(list, 0, LV_PART_MAIN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    // The arrow keys move between the rows.
    lvgl_grid_navigation_add(list);
    return list;
}

void eventListAddMessage(lv_obj_t* list, const char* message) {
    lv_obj_set_width(addLabel(list, message, FONT_SIZE_DEFAULT), LV_PCT(100));
}

size_t eventListRowIndex(const lv_obj_t* row) {
    return static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(const_cast<lv_obj_t*>(row))));
}

void eventListAddEvents(lv_obj_t* list, const std::vector<CalendarEvent>& events,
                        const CalendarDate& firstDay, const CalendarDate& today,
                        tt::std::vector<CalendarEventRef>& refs, lv_event_cb_t onClicked, void* userData) {
    char firstKey[11] {};
    calendarDateKey(firstDay, firstKey);

    std::vector<Entry> entries;
    entries.reserve(events.size());
    for (const CalendarEvent& event : events) {
        Entry entry {{}, &event};
        const bool startsLater = strcmp(event.startDate, firstKey) > 0;
        memcpy(entry.day, startsLater ? event.startDate : firstKey, sizeof(entry.day) - 1);
        entries.push_back(entry);
    }
    // Events arrive ordered by instant, which with time zones is not always ordered by date.
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& left, const Entry& right) {
        return strcmp(left.day, right.day) < 0;
    });

    const char* shownDay = "";
    for (const Entry& entry : entries) {
        if (strcmp(entry.day, shownDay) != 0) {
            addHeader(list, entry.day, today);
            shownDay = entry.day;
        }
        lv_obj_t* row = addRow(list, *entry.event, entry.day, today);
        CalendarEventRef ref;
        memcpy(ref.uid, entry.event->uid, sizeof(ref.uid));
        memcpy(ref.localId, entry.event->recurrenceLocalId, sizeof(ref.localId));
        memcpy(ref.startDate, entry.event->startDate, sizeof(ref.startDate));
        if (!calendarEventStartTime(*entry.event, ref.startTime)) ref.startTime = 0;
        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(refs.size())));
        lv_obj_add_event_cb(row, onClicked, LV_EVENT_SHORT_CLICKED, userData);
        refs.push_back(ref);
    }
}
