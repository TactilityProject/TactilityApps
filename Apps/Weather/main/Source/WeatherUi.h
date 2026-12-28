// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Window construction, page switching and the shared widget toolkit */
void createWidgets(lv_obj_t* parent, Context* context);
void destroyWidgets(lv_event_t* event);
void showPage(Context* context, int page);
lv_result_t queueUi(lv_async_cb_t callback, void* argument);

lv_obj_t* createRow(lv_obj_t* parent, bool spaceBetween = false);
lv_obj_t* createLabel(lv_obj_t* parent, const char* text, LvglFontSize font);
lv_obj_t* createLabel(lv_obj_t* parent, const char* text, LvglFontSize font, lv_color_t color);
lv_obj_t* createTextField(lv_obj_t* parent, const char* placeholder = nullptr, const char* text = nullptr);
lv_obj_t* createChipGroup(Context* context, lv_obj_t* parent, const char* caption, const char* const* options,
                          int count, lv_obj_t** chips, ChipChoice* choices, lv_event_cb_t callback, const int* values);
void makeFocusable(lv_obj_t* object);
