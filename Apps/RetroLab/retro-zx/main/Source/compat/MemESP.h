// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

class MemESP {
public:
    static uint8_t* rom[5];
    static uint8_t* ram[8];
    static uint8_t* ramCurrent[4];
    static bool ramContended[4];
    static uint8_t romInUse;
    static uint8_t romLatch;
    static uint8_t bankLatch;
    static uint8_t pagingmode2A3;
    static uint8_t lastContendedMemReadWrite;
    static uint8_t readbyte(uint16_t address);
    static uint16_t readword(uint16_t address);
    static void writebyte(uint16_t address, uint8_t value);
    static void writeword(uint16_t address, uint16_t value);
};
