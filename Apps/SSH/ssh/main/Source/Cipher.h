// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ssh_app {

/** chacha20-poly1305@openssh.com for one direction */
class Cipher {
    uint8_t mainKey[32];
    uint8_t lengthKey[32];

public:
    static constexpr size_t TAG_SIZE = 16;

    void setKey(const uint8_t key[64]);
    /** Encrypts `size` bytes (length field included) in place and writes the tag */
    void seal(uint32_t sequence, uint8_t* packet, size_t size, uint8_t tag[16]) const;
    uint32_t decryptLength(uint32_t sequence, const uint8_t encrypted[4]) const;
    /** Verifies the tag, then decrypts `size` bytes (length field included) in place */
    bool open(uint32_t sequence, uint8_t* packet, size_t size, const uint8_t tag[16]) const;
};

}
