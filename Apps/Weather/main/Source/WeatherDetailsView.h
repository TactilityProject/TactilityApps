// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WeatherContext.h"

/* Details page */
void createDetailsTile(Context* context, lv_obj_t* parent);
void applyDetails(Context* context);
void applyDetailsAsync(void* argument);
void addValueRow(Context* context, lv_obj_t* parent, const char* caption, lv_obj_t** rowOut, lv_obj_t** valueOut);
void setRowVisible(lv_obj_t* row, bool visible);
