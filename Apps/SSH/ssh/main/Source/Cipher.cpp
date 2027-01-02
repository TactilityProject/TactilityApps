// SPDX-License-Identifier: GPL-3.0-or-later
#include "Cipher.h"

#include <string.h>

extern "C" {
#include "monocypher.h"
}

namespace ssh_app {

namespace {

void makeNonce(uint32_t sequence, uint8_t nonce[8]) {
    memset(nonce, 0, 4);
    nonce[4] = static_cast<uint8_t>(sequence >> 24);
    nonce[5] = static_cast<uint8_t>(sequence >> 16);
    nonce[6] = static_cast<uint8_t>(sequence >> 8);
    nonce[7] = static_cast<uint8_t>(sequence);
}

}

void Cipher::setKey(const uint8_t key[64]) {
    memcpy(mainKey, key, 32);
    memcpy(lengthKey, key + 32, 32);
}

void Cipher::seal(uint32_t sequence, uint8_t* packet, size_t size, uint8_t tag[16]) const {
    uint8_t nonce[8];
    makeNonce(sequence, nonce);
    crypto_chacha20_djb(packet, packet, 4, lengthKey, nonce, 0);
    crypto_chacha20_djb(packet + 4, packet + 4, size - 4, mainKey, nonce, 1);
    uint8_t polyKey[32];
    crypto_chacha20_djb(polyKey, nullptr, sizeof(polyKey), mainKey, nonce, 0);
    crypto_poly1305(tag, packet, size, polyKey);
    crypto_wipe(polyKey, sizeof(polyKey));
}

uint32_t Cipher::decryptLength(uint32_t sequence, const uint8_t encrypted[4]) const {
    uint8_t nonce[8];
    makeNonce(sequence, nonce);
    uint8_t plain[4];
    crypto_chacha20_djb(plain, encrypted, 4, lengthKey, nonce, 0);
    return (static_cast<uint32_t>(plain[0]) << 24) | (static_cast<uint32_t>(plain[1]) << 16) | (static_cast<uint32_t>(plain[2]) << 8) | plain[3];
}

bool Cipher::open(uint32_t sequence, uint8_t* packet, size_t size, const uint8_t tag[16]) const {
    uint8_t nonce[8];
    makeNonce(sequence, nonce);
    uint8_t polyKey[32];
    crypto_chacha20_djb(polyKey, nullptr, sizeof(polyKey), mainKey, nonce, 0);
    uint8_t expected[16];
    crypto_poly1305(expected, packet, size, polyKey);
    crypto_wipe(polyKey, sizeof(polyKey));
    if (crypto_verify16(expected, tag) != 0) return false;
    crypto_chacha20_djb(packet, packet, 4, lengthKey, nonce, 0);
    crypto_chacha20_djb(packet + 4, packet + 4, size - 4, mainKey, nonce, 1);
    return true;
}

}
