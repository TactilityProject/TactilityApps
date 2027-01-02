// SPDX-License-Identifier: GPL-3.0-or-later
// Host replacement for the tests
#pragma once

using SemaphoreHandle_t = void*;
constexpr int portMAX_DELAY = -1;
inline void xSemaphoreTake(SemaphoreHandle_t, int) {}
inline void xSemaphoreGive(SemaphoreHandle_t) {}
