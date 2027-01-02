// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for the SDK header: the user data directory is $SSH_TEST_HOME.
#pragma once

#include <stdio.h>
#include <stdlib.h>

typedef int error_t;
#ifndef ERROR_NONE
#define ERROR_NONE 0
#endif

inline error_t app_paths_get_user_data_directory(const char*, char* out, size_t size) {
    const char* home = getenv("SSH_TEST_HOME");
    if (home == nullptr) return 1;
    return static_cast<size_t>(snprintf(out, size, "%s", home)) < size ? ERROR_NONE : 1;
}
