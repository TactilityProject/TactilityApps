// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

class Ports {
public:
    static uint8_t input(uint16_t address);
    static void output(uint16_t address, uint8_t value);
    static uint8_t port254;
};
