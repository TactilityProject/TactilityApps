// SPDX-License-Identifier: GPL-3.0-or-later
#include "Cipher.h"
extern "C" {
#include "monocypher.h"
}
#include <cassert>
#include <cstdio>
#include <cstring>

static void hex(const char* text, uint8_t* out) {
    for (size_t i = 0; text[2 * i] != '\0'; i++) {
        unsigned value;
        sscanf(text + 2 * i, "%2x", &value);
        out[i] = static_cast<uint8_t>(value);
    }
}

int main() {
    // chacha20-poly1305@openssh.com, vector computed with Python's cryptography package
    {
        uint8_t key[64];
        for (int i = 0; i < 64; i++) key[i] = static_cast<uint8_t>(i);
        uint8_t plain[20], packet[20], expected[36], tag[16];
        hex("000000100a68656c6c6f00000000000000000000", plain);
        hex("a39afcba222e702f22ec2a5e6c6dbbf0d78fd32c4ceabf08b931f0db7431cdd90a90c193", expected);
        ssh_app::Cipher cipher;
        cipher.setKey(key);
        memcpy(packet, plain, 20);
        cipher.seal(7, packet, 20, tag);
        assert(memcmp(packet, expected, 20) == 0);
        assert(memcmp(tag, expected + 20, 16) == 0);
        assert(cipher.decryptLength(7, packet) == 16);
        assert(cipher.open(7, packet, 20, tag));
        assert(memcmp(packet, plain, 20) == 0);

        memcpy(packet, expected, 20);
        packet[9] ^= 1;
        assert(!cipher.open(7, packet, 20, tag));
        memcpy(packet, expected, 20);
        assert(!cipher.open(8, packet, 20, tag));
    }
    puts("CryptoTests passed");
}
