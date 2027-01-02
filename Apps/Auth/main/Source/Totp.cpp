// SPDX-License-Identifier: GPL-3.0-or-later
#include "Totp.h"

#include <string.h>

#include <crypt/primitives.h>
#include <monocypher.h>
#include <monocypher-ed25519.h>

namespace auth {

namespace {

struct Sha1 {
    uint32_t state[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    uint8_t block[64];
    size_t used = 0;
    uint64_t total = 0;

    static uint32_t rotate(uint32_t value, int count) { return (value << count) | (value >> (32 - count)); }

    void transform() {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) {
            w[i] = static_cast<uint32_t>(block[4 * i]) << 24 | static_cast<uint32_t>(block[4 * i + 1]) << 16 |
                static_cast<uint32_t>(block[4 * i + 2]) << 8 | block[4 * i + 3];
        }
        for (int i = 16; i < 80; i++) w[i] = rotate(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            const uint32_t next = rotate(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotate(b, 30);
            b = a;
            a = next;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        crypto_wipe(w, sizeof(w));
    }

    void update(const uint8_t* data, size_t length) {
        total += length;
        for (size_t i = 0; i < length; i++) {
            block[used++] = data[i];
            if (used == sizeof(block)) {
                transform();
                used = 0;
            }
        }
    }

    void finish(uint8_t hash[20]) {
        const uint64_t bits = total * 8;
        const uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (used != 56) update(&zero, 1);
        uint8_t size[8];
        for (int i = 0; i < 8; i++) size[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(size, sizeof(size));
        for (int i = 0; i < 20; i++) hash[i] = static_cast<uint8_t>(state[i / 4] >> (24 - 8 * (i % 4)));
    }
};

/** HMAC (RFC 2104) for a hash with a 64 byte block. */
template <typename Hash, size_t HASH_SIZE>
void hmac(const uint8_t* key, size_t keyLength, const uint8_t* data, size_t length, uint8_t* mac) {
    uint8_t pad[64] = {};
    if (keyLength > sizeof(pad)) {
        Hash hash;
        hash.update(key, keyLength);
        hash.finish(pad);
    } else {
        memcpy(pad, key, keyLength);
    }
    for (auto& byte : pad) byte ^= 0x36;
    Hash inner;
    inner.update(pad, sizeof(pad));
    inner.update(data, length);
    uint8_t digest[HASH_SIZE];
    inner.finish(digest);
    // Turns the inner pad (0x36) into the outer pad (0x5c)
    for (auto& byte : pad) byte ^= 0x36 ^ 0x5c;
    Hash outer;
    outer.update(pad, sizeof(pad));
    outer.update(digest, sizeof(digest));
    outer.finish(mac);
    crypto_wipe(pad, sizeof(pad));
    crypto_wipe(digest, sizeof(digest));
    crypto_wipe(&inner, sizeof(inner));
    crypto_wipe(&outer, sizeof(outer));
}

}

bool totpCode(const Account& account, uint64_t unixSeconds, char code[CODE_SIZE]) {
    const uint64_t counter = unixSeconds / account.period;
    uint8_t message[8];
    for (int i = 0; i < 8; i++) message[i] = static_cast<uint8_t>(counter >> (56 - 8 * i));

    uint8_t mac[64];
    size_t macSize = 0;
    switch (account.algorithm) {
        case Algorithm::Sha1:
            hmac<Sha1, 20>(account.secret, account.secretLength, message, sizeof(message), mac);
            macSize = 20;
            break;
        case Algorithm::Sha256:
            if (crypt_hmac_sha256(account.secret, account.secretLength, message, sizeof(message), mac) != ERROR_NONE) {
                code[0] = '\0';
                return false;
            }
            macSize = 32;
            break;
        case Algorithm::Sha512:
            crypto_sha512_hmac(mac, account.secret, account.secretLength, message, sizeof(message));
            macSize = 64;
            break;
    }

    const size_t offset = mac[macSize - 1] & 0x0f;
    uint32_t value = static_cast<uint32_t>(mac[offset] & 0x7f) << 24 | static_cast<uint32_t>(mac[offset + 1]) << 16 |
        static_cast<uint32_t>(mac[offset + 2]) << 8 | mac[offset + 3];
    for (int i = account.digits - 1; i >= 0; i--) {
        code[i] = static_cast<char>('0' + value % 10);
        value /= 10;
    }
    code[account.digits] = '\0';
    crypto_wipe(mac, sizeof(mac));
    return true;
}

}
