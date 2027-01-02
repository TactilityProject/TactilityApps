// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for the SDK header, on OpenSSL.
#pragma once

#include <openssl/evp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <tactility/error.h>

inline EVP_PKEY* hostPrivateKey(int type, const uint8_t key[32]) {
    EVP_PKEY* pkey = EVP_PKEY_new_raw_private_key(type, nullptr, key, 32);
    if (pkey == nullptr) abort();
    return pkey;
}

inline void hostPublicKey(int type, const uint8_t key[32], uint8_t publicKey[32]) {
    EVP_PKEY* pkey = hostPrivateKey(type, key);
    size_t size = 32;
    if (EVP_PKEY_get_raw_public_key(pkey, publicKey, &size) != 1) abort();
    EVP_PKEY_free(pkey);
}

inline void crypt_ed25519_get_public_key(const uint8_t privateKey[32], uint8_t publicKey[32]) {
    hostPublicKey(EVP_PKEY_ED25519, privateKey, publicKey);
}

inline void crypt_ed25519_sign(const uint8_t privateKey[32], const void* message, size_t length, uint8_t signature[64]) {
    EVP_PKEY* pkey = hostPrivateKey(EVP_PKEY_ED25519, privateKey);
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    size_t size = 64;
    if (EVP_DigestSignInit(context, nullptr, nullptr, nullptr, pkey) != 1 ||
        EVP_DigestSign(context, signature, &size, static_cast<const uint8_t*>(message), length) != 1) abort();
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(pkey);
}

inline bool crypt_ed25519_verify(const uint8_t publicKey[32], const void* message, size_t length, const uint8_t signature[64]) {
    EVP_PKEY* pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, publicKey, 32);
    if (pkey == nullptr) return false;
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    const bool valid = EVP_DigestVerifyInit(context, nullptr, nullptr, nullptr, pkey) == 1 &&
        EVP_DigestVerify(context, signature, 64, static_cast<const uint8_t*>(message), length) == 1;
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(pkey);
    return valid;
}

inline error_t crypt_x25519_get_public_key(const uint8_t privateKey[32], uint8_t publicKey[32]) {
    hostPublicKey(EVP_PKEY_X25519, privateKey, publicKey);
    return ERROR_NONE;
}

inline error_t crypt_x25519_exchange(const uint8_t privateKey[32], const uint8_t peerPublicKey[32], uint8_t secret[32]) {
    EVP_PKEY* pkey = hostPrivateKey(EVP_PKEY_X25519, privateKey);
    EVP_PKEY* peer = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, peerPublicKey, 32);
    EVP_PKEY_CTX* context = EVP_PKEY_CTX_new(pkey, nullptr);
    size_t size = 32;
    const bool ok = peer != nullptr && EVP_PKEY_derive_init(context) == 1 && EVP_PKEY_derive_set_peer(context, peer) == 1 &&
        EVP_PKEY_derive(context, secret, &size) == 1;
    EVP_PKEY_CTX_free(context);
    EVP_PKEY_free(peer);
    EVP_PKEY_free(pkey);
    return ok ? ERROR_NONE : ERROR_INVALID_ARGUMENT;
}
