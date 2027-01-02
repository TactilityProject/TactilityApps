// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Buffer.h"

namespace ssh_app {

struct KeyPair {
    uint8_t publicKey[32];
    /** OpenSSH layout: seed followed by the public key */
    uint8_t secretKey[64];
};

void base64Encode(const uint8_t* data, size_t size, Buffer& out);
/** Skips whitespace. @return false for any other invalid input */
bool base64Decode(const char* text, size_t size, Buffer& out);

/** The "ssh-ed25519" public key blob */
void publicKeyBlob(const uint8_t publicKey[32], Buffer& out);
/** "ssh-ed25519 <base64> <comment>\n". @return false when out of memory */
bool publicKeyLine(const uint8_t publicKey[32], const char* comment, Buffer& out);
/** "SHA256:<unpadded base64>" of a key blob, NUL-terminated. @param out at least 52 bytes */
[[nodiscard]] bool fingerprint(const uint8_t* blob, size_t size, char* out);

/** The key pair of a 32 byte Ed25519 seed */
void keyPairFromSeed(const uint8_t seed[32], KeyPair& out);

/** Writes an unencrypted openssh-key-v1 file */
void encodePrivateKey(const KeyPair& key, const char* comment, uint32_t check, Buffer& out);

enum class KeyParseResult {
    Ok,
    Encrypted,
    Unsupported,
    Invalid
};

KeyParseResult parsePrivateKey(const char* text, size_t size, KeyPair& out);

}
