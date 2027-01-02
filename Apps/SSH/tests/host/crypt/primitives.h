// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for the SDK header, on OpenSSL.
#pragma once

#include <openssl/evp.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/random.h>
#include <tactility/error.h>

#define CRYPT_SHA256_SIZE 32

/** Set by a test to make crypt_random() fail */
inline bool hostRandomFails = false;

inline error_t crypt_random(void* out, size_t length) {
    if (hostRandomFails) return ERROR_RESOURCE;
    auto* bytes = static_cast<uint8_t*>(out);
    while (length > 0) {
        const auto count = getrandom(bytes, length, 0);
        if (count <= 0) return ERROR_RESOURCE;
        bytes += count;
        length -= static_cast<size_t>(count);
    }
    return ERROR_NONE;
}

inline error_t crypt_sha256(const void* data, size_t length, uint8_t hash[CRYPT_SHA256_SIZE]) {
    return EVP_Digest(data, length, hash, nullptr, EVP_sha256(), nullptr) == 1 ? ERROR_NONE : ERROR_RESOURCE;
}
