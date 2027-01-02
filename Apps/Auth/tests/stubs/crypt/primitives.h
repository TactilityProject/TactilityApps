// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for the SDK header, on OpenSSL.
#pragma once

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <stddef.h>
#include <stdint.h>
#include <tactility/error.h>

/** Set by a test to make crypt_hmac_sha256() fail */
inline bool hostHmacFails = false;

inline error_t crypt_hmac_sha256(const uint8_t* key, size_t keyLength, const void* data, size_t length, uint8_t mac[32]) {
    if (hostHmacFails) return ERROR_RESOURCE;
    unsigned size = 32;
    const auto* bytes = static_cast<const uint8_t*>(data);
    return HMAC(EVP_sha256(), key, static_cast<int>(keyLength), bytes, length, mac, &size) != nullptr ? ERROR_NONE : ERROR_RESOURCE;
}
