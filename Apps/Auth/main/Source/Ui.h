// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "App.h"

namespace auth {

/** Builds the page when it's new or changed. Call it on the app task, without the LVGL lock. */
void updateWindow(App* app);

/** Changes the page, which the app task then builds. Call it with the LVGL lock held. */
void showPage(App* app, Page page);

}
