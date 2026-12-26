// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "AppContext.h"

#include <lvgl.h>

namespace gpsviewer {

UiState* uiAllocate(AppContext& context);
void uiFree(UiState* ui);

// Builds the widgets of the window. Requires the LVGL lock.
void uiCreateWidgets(lv_obj_t* root, AppContext* context);
// For LV_EVENT_DELETE of the window's root, before the other widgets are deleted
void uiDestroyWidgets(lv_event_t* event);

// Switches between the normal dark and the tactical red palette. Stores the choice and rebuilds the
// widget tree. LVGL thread only.
void setNightMode(AppContext& context, bool enable);

} // namespace gpsviewer
