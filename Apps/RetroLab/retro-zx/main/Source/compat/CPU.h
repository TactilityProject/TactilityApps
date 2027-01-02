// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

class CPU {
public:
    static uint32_t tstates;
    static uint32_t stFrame;
    static uint32_t statesInFrame;
    static uint64_t global_tstates;
    static uint8_t IntStart;
    static uint8_t IntEnd;
    static uint8_t latetiming;
};
