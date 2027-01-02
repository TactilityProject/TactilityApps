// SPDX-License-Identifier: GPL-3.0-or-later
// Host replacement of the device encryption for the tests. It only scrambles.
#pragma once

#include <stddef.h>
#include <stdint.h>

inline uint8_t stubDeviceKey = 0x5a;
inline uint8_t stubRandomState = 1;

inline void crypt_generate_iv(uint8_t iv[16]) {
    for (int i = 0; i < 16; i++) iv[i] = stubRandomState = static_cast<uint8_t>(stubRandomState * 29 + 7);
}

inline int crypt_encrypt(const uint8_t iv[16], const uint8_t* in, uint8_t* out, size_t length) {
    if (length == 0 || length % 16 != 0) return -1;
    for (size_t i = 0; i < length; i++) out[i] = static_cast<uint8_t>(in[i] ^ stubDeviceKey ^ iv[i % 16]);
    return 0;
}

inline int crypt_decrypt(const uint8_t iv[16], const uint8_t* in, uint8_t* out, size_t length) {
    return crypt_encrypt(iv, in, out, length);
}
