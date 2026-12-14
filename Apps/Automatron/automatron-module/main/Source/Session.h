// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Input.h"

#include <automatron.h>

#include <cstdint>

constexpr uint32_t DEFAULT_TIMEOUT_MS = 5000;
constexpr size_t LAST_ERROR_SIZE = 192;

struct AutomatronSession {
    AutomatronOutputFn output = nullptr;
    void* outputContext = nullptr;
    uint32_t timeoutMs = DEFAULT_TIMEOUT_MS;
    uint32_t passed = 0;
    uint32_t failed = 0;
    Input* input = nullptr;
    char lastError[LAST_ERROR_SIZE] {};
};

/** Writes formatted output through the output function of the session */
void sessionPrint(AutomatronSession* session, const char* format, ...) __attribute__((format(printf, 2, 3)));

/** Stores the reason of a failure for get_last_error() and returns @a error */
error_t sessionFail(AutomatronSession* session, error_t error, const char* format, ...) __attribute__((format(printf, 3, 4)));

inline uint32_t sessionTimeout(const AutomatronSession* session, uint32_t timeoutMs) {
    return timeoutMs != 0 ? timeoutMs : session->timeoutMs;
}
