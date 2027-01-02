// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "App.h"
#include "Import.h"

namespace auth {

/**
 * Imports a link or secret into the inbox and wakes the app task. Safe to call from any task.
 * @param[out] dropped accounts that didn't fit into the inbox
 * @return the number of accounts added to the inbox, or -1 when the value isn't understood
 */
int deliver(Inbox& inbox, const char* name, const char* value, size_t* dropped = nullptr);

}
