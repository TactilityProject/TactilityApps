// SPDX-License-Identifier: GPL-3.0-or-later
#include "Keys.h"
#include "Storage.h"

#include <crypt/primitives.h>
#include "Wire.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

using namespace ssh_app;

int main() {
    {
        Buffer out;
        base64Encode(reinterpret_cast<const uint8_t*>("foobar"), 6, out);
        assert(out.size() == 8 && memcmp(out.data(), "Zm9vYmFy", 8) == 0);
        out.clear();
        base64Encode(reinterpret_cast<const uint8_t*>("fo"), 2, out);
        assert(out.size() == 4 && memcmp(out.data(), "Zm8=", 4) == 0);
        out.clear();
        assert(base64Decode("Zm9v\nYmE=", 9, out));
        assert(out.size() == 5 && memcmp(out.data(), "fooba", 5) == 0);
        out.clear();
        assert(!base64Decode("Zm9v!", 5, out));
        for (const char* bad : { "=", "==", "A", "Zm9vA", "Zm8", "Zm8==", "Zg=", "Z===", "Zm9v=" }) {
            out.clear();
            assert(!base64Decode(bad, strlen(bad), out));
        }
        for (const char* good : { "", "Zg==", "Zm8=", "Zm9v", " Zm8\n=\n" }) {
            out.clear();
            assert(base64Decode(good, strlen(good), out));
        }
    }
    KeyPair key {};
    uint8_t seed[32];
    for (int i = 0; i < 32; i++) seed[i] = static_cast<uint8_t>(i + 1);
    keyPairFromSeed(seed, key);
    assert(memcmp(key.secretKey, seed, 32) == 0);
    assert(memcmp(key.secretKey + 32, key.publicKey, 32) == 0);
    {
        uint8_t bytes[64] = {};
        assert(randomBytes(bytes, sizeof(bytes)));
        hostRandomFails = true;
        assert(!randomBytes(bytes, sizeof(bytes)));
        hostRandomFails = false;
    }
    {
        Buffer blob;
        publicKeyBlob(key.publicKey, blob);
        assert(blob.size() == 4 + 11 + 4 + 32);
        assert(memcmp(blob.data() + 4, "ssh-ed25519", 11) == 0);
        assert(memcmp(blob.data() + 19, key.publicKey, 32) == 0);
        char print[64];
        assert(fingerprint(blob.data(), blob.size(), print));
        assert(strlen(print) == 7 + 43 && strncmp(print, "SHA256:", 7) == 0);
        // From ssh-keygen -lf, for the public key that OpenSSL derives from this seed
        assert(strcmp(print, "SHA256:eVkCKHnc5RjanBduU2vmOecbFl3M9wOgHdk24INJytY") == 0);
    }
    {
        Buffer line;
        publicKeyLine(key.publicKey, "tactility", line);
        assert(memcmp(line.data(), "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI", 37) == 0);
        assert(memcmp(line.data() + line.size() - 11, " tactility\n", 11) == 0);
    }
    Buffer file;
    encodePrivateKey(key, "tactility", 0x12345678, file);
    {
        KeyPair parsed {};
        auto* text = reinterpret_cast<const char*>(file.data());
        assert(parsePrivateKey(text, file.size(), parsed) == KeyParseResult::Ok);
        assert(memcmp(parsed.secretKey, key.secretKey, 64) == 0);
        assert(memcmp(parsed.publicKey, key.publicKey, 32) == 0);
        assert(parsePrivateKey(text, file.size() / 2, parsed) == KeyParseResult::Invalid);
        assert(parsePrivateKey("garbage", 7, parsed) == KeyParseResult::Invalid);
    }
    {
        // Header of a key with cipher aes256-ctr and kdf bcrypt
        Buffer raw, armored;
        const char header[] = "openssh-key-v1\0\0\0\0\x0a" "aes256-ctr\0\0\0\x06" "bcrypt";
        raw.append(header, sizeof(header) - 1);
        const char* begin = "-----BEGIN OPENSSH PRIVATE KEY-----\n";
        const char* end = "\n-----END OPENSSH PRIVATE KEY-----\n";
        armored.append(begin, strlen(begin));
        base64Encode(raw.data(), raw.size(), armored);
        armored.append(end, strlen(end));
        KeyPair parsed {};
        assert(parsePrivateKey(reinterpret_cast<const char*>(armored.data()), armored.size(), parsed) == KeyParseResult::Encrypted);
    }
    {
        const char* rsa = "-----BEGIN RSA PRIVATE KEY-----\nAAAA\n-----END RSA PRIVATE KEY-----\n";
        KeyPair parsed {};
        assert(parsePrivateKey(rsa, strlen(rsa), parsed) == KeyParseResult::Unsupported);
    }
    {
        KeyPair mismatched = key;
        mismatched.secretKey[0] ^= 0xff;
        Buffer text;
        encodePrivateKey(mismatched, "tactility", 1, text);
        KeyPair parsed {};
        assert(parsePrivateKey(reinterpret_cast<const char*>(text.data()), text.size(), parsed) == KeyParseResult::Invalid);
    }
    {
        // Private sections with a given tail after the key: comment and padding
        auto parseWithTail = [&key](const void* tail, size_t tailSize) {
            Buffer blob, secret, raw, armored;
            publicKeyBlob(key.publicKey, blob);
            putU32(secret, 7);
            putU32(secret, 7);
            publicKeyBlob(key.publicKey, secret);
            putString(secret, key.secretKey, 64);
            secret.append(tail, tailSize);
            raw.append("openssh-key-v1", 15);
            putString(raw, "none");
            putString(raw, "none");
            putString(raw, "");
            putU32(raw, 1);
            putString(raw, blob.data(), blob.size());
            putString(raw, secret.data(), secret.size());
            const char* begin = "-----BEGIN OPENSSH PRIVATE KEY-----\n";
            const char* end = "\n-----END OPENSSH PRIVATE KEY-----\n";
            armored.append(begin, strlen(begin));
            base64Encode(raw.data(), raw.size(), armored);
            armored.append(end, strlen(end));
            KeyPair parsed {};
            const auto result = parsePrivateKey(reinterpret_cast<const char*>(armored.data()), armored.size(), parsed);
            KeyPair empty {};
            if (result != KeyParseResult::Ok) assert(memcmp(&parsed, &empty, sizeof(parsed)) == 0);
            return result;
        };
        assert(parseWithTail("\0\0\0\0\1\2\3\4\5", 9) == KeyParseResult::Ok);
        assert(parseWithTail("\0\0\0\x09" "123456789", 13) == KeyParseResult::Ok);
        assert(parseWithTail("", 0) == KeyParseResult::Invalid);
        assert(parseWithTail("\0\0\0\x40" "short", 9) == KeyParseResult::Invalid);
        assert(parseWithTail("\0\0\0\0\1\2\9\4\5", 9) == KeyParseResult::Invalid);
    }
    puts("KeysTests passed");
}
