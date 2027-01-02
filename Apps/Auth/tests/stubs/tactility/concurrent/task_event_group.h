// SPDX-License-Identifier: GPL-3.0-or-later
// Host replacement for the tests
#pragma once

#include <stdint.h>

struct TaskEventGroup {};
inline void task_event_group_signal(TaskEventGroup*, uint32_t) {}
