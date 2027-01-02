// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

class VIDEO {
public:
    static void (*Draw)(unsigned int states, bool contended);
    static void (*Draw_Opcode)(bool contended);
    static uint8_t borderColor;
};
