// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for the SDK header.
#pragma once

#include <stddef.h>
#include <string.h>
#include <tactility/error.h>

/** Set by a test to make crypt_random() fail */
inline bool hostRandomFails = false;

inline error_t crypt_random(void* out, size_t length) {
    if (hostRandomFails) return ERROR_RESOURCE;
    memset(out, 0xab, length);
    return ERROR_NONE;
}
