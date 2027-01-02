// SPDX-License-Identifier: GPL-3.0-or-later
#include <crypt/primitives.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "Base32.h"
#include "Import.h"
#include "Totp.h"

using namespace auth;

static bool decodesTo(const char* text, const char* expected) {
    uint8_t out[64];
    size_t length = 0;
    if (!decodeBase32(text, out, sizeof(out), length)) return false;
    return length == strlen(expected) && memcmp(out, expected, length) == 0;
}

static void testBase32() {
    assert(decodesTo("MY======", "f"));
    assert(decodesTo("MZXQ====", "fo"));
    assert(decodesTo("MZXW6===", "foo"));
    assert(decodesTo("MZXW6YQ=", "foob"));
    assert(decodesTo("MZXW6YTB", "fooba"));
    assert(decodesTo("MZXW6YTBOI======", "foobar"));
    assert(decodesTo("mzxw 6ytb-oi", "foobar"));
    uint8_t out[4];
    size_t length;
    assert(!decodeBase32("", out, sizeof(out), length));
    assert(!decodeBase32("====", out, sizeof(out), length));
    assert(!decodeBase32("M", out, sizeof(out), length));
    assert(!decodeBase32("MZ1W", out, sizeof(out), length));
    assert(!decodeBase32("MY==MY", out, sizeof(out), length));
    assert(!decodeBase32("MZXW6YTBOI", out, sizeof(out), length));
}

static void testTotp() {
    struct Vector { uint64_t time; const char* sha1; const char* sha256; const char* sha512; };
    const Vector vectors[] = {
        { 59, "94287082", "46119246", "90693936" },
        { 1111111109, "07081804", "68084774", "25091201" },
        { 1111111111, "14050471", "67062674", "99943326" },
        { 1234567890, "89005924", "91819424", "93441116" },
        { 2000000000, "69279037", "90698825", "38618901" },
        { 20000000000ULL, "65353130", "77737706", "47863826" },
    };
    const char* seed = "1234567890123456789012345678901234567890123456789012345678901234";
    auto check = [seed](Algorithm algorithm, size_t secretLength, uint64_t time, const char* expected) {
        Account account;
        account.algorithm = algorithm;
        account.digits = 8;
        account.secretLength = static_cast<uint8_t>(secretLength);
        memcpy(account.secret, seed, secretLength);
        char code[CODE_SIZE];
        assert(totpCode(account, time, code));
        assert(strcmp(code, expected) == 0);
    };
    for (const auto& vector : vectors) {
        check(Algorithm::Sha1, 20, vector.time, vector.sha1);
        check(Algorithm::Sha256, 32, vector.time, vector.sha256);
        check(Algorithm::Sha512, 64, vector.time, vector.sha512);
    }
    // A secret longer than the SHA-1 block is hashed first (checked against Python's hmac)
    Account account;
    account.secretLength = 100;
    memset(account.secret, 'k', 100);
    char code[CODE_SIZE];
    assert(totpCode(account, 59, code));
    assert(strcmp(code, "237130") == 0);

    account.algorithm = Algorithm::Sha256;
    hostHmacFails = true;
    assert(!totpCode(account, 59, code));
    assert(code[0] == '\0');
    hostHmacFails = false;
}

static void testUri() {
    Account account;
    assert(importUri("otpauth://totp/Example:alice%40mail.com?secret=MZXW6YTBOI&issuer=Example", account) == ImportResult::Ok);
    assert(strcmp(account.name, "Example:alice@mail.com") == 0);
    assert(account.secretLength == 6 && memcmp(account.secret, "foobar", 6) == 0);
    assert(account.algorithm == Algorithm::Sha1 && account.digits == 6 && account.period == 30);

    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&issuer=Big+Co&algorithm=SHA512&digits=8&period=60", account) == ImportResult::Ok);
    assert(strcmp(account.name, "Big Co:bob") == 0);
    assert(account.algorithm == Algorithm::Sha512 && account.digits == 8 && account.period == 60);

    assert(importUri("otpauth://hotp/bob?secret=MZXW6YTBOI&counter=1", account) == ImportResult::Unsupported);
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&algorithm=MD5", account) == ImportResult::Unsupported);
    assert(importUri("otpauth://totp/bob", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/bob?secret=!!", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&digits=12", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&period=0", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/bob%2?secret=MZXW6YTBOI", account) == ImportResult::Invalid);
    assert(importUri("https://example.com", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/?secret=MZXW6YTBOI", account) == ImportResult::Invalid);

    assert(importSecret("  work ", "mzxw 6ytb oi", account) == ImportResult::Ok);
    assert(strcmp(account.name, "work") == 0 && account.secretLength == 6);
    assert(importSecret("", "MZXW6YTBOI", account) == ImportResult::Invalid);
    assert(importSecret("work", "", account) == ImportResult::Invalid);
}

struct Collected { Account accounts[4]; int count = 0; };

static void collect(const Account& account, void* context) {
    auto* collected = static_cast<Collected*>(context);
    if (collected->count < 4) collected->accounts[collected->count] = account;
    collected->count++;
}

static void testMigration() {
    Collected collected;
    int skipped = 0;
    assert(importLink("otpauth-migration://offline?data=Ch4KBmZvb2JhchIFYWxpY2UaB0V4YW1wbGUgASgBMAIKHAoGZm9vYmFyEgdCaWc6Ym9iGgNCaWcgAigCMAIKGQoGZm9vYmFyEgdjb3VudGVyGgAgASgBMAEQARgB", collect, &collected, skipped) == ImportResult::Ok);
    assert(collected.count == 2 && skipped == 1);
    assert(strcmp(collected.accounts[0].name, "Example:alice") == 0);
    assert(collected.accounts[0].secretLength == 6 && memcmp(collected.accounts[0].secret, "foobar", 6) == 0);
    assert(collected.accounts[0].digits == 6 && collected.accounts[0].algorithm == Algorithm::Sha1);
    assert(strcmp(collected.accounts[1].name, "Big:bob") == 0);
    assert(collected.accounts[1].digits == 8 && collected.accounts[1].algorithm == Algorithm::Sha256);

    Collected none;
    assert(importLink("otpauth-migration://offline?data=Cv8B", collect, &none, skipped) == ImportResult::Invalid);
    assert(importLink("otpauth-migration://offline?data=%%%", collect, &none, skipped) == ImportResult::Invalid);
    assert(importLink("otpauth-migration://offline", collect, &none, skipped) == ImportResult::Invalid);
    assert(none.count == 0);

    assert(importLink("otpauth://totp/bob?secret=MZXW6YTBOI", collect, &none, skipped) == ImportResult::Ok);
    assert(none.count == 1 && skipped == 0);
}

static std::string base64(const std::string& data) {
    const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    uint32_t buffer = 0;
    int bits = 0;
    for (const char c : data) {
        buffer = (buffer << 8) | static_cast<uint8_t>(c);
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out += alphabet[(buffer >> bits) & 0x3f];
        }
    }
    if (bits > 0) out += alphabet[(buffer << (6 - bits)) & 0x3f];
    while (out.size() % 4 != 0) out += '=';
    return out;
}

/** A length delimited protobuf field shorter than 128 bytes or so. */
static std::string field(int number, const std::string& bytes) {
    std::string out(1, static_cast<char>(number << 3 | 2));
    size_t length = bytes.size();
    while (length >= 0x80) {
        out += static_cast<char>(length | 0x80);
        length >>= 7;
    }
    out += static_cast<char>(length);
    return out + bytes;
}

static std::string varint(int number, int value) {
    return { static_cast<char>(number << 3), static_cast<char>(value) };
}

static const std::string ENTRY = field(1, "foobar") + field(2, "alice");

static ImportResult migrate(const std::string& data, Collected& collected) {
    int skipped = 0;
    return importLink(("otpauth-migration://offline?data=" + data).c_str(), collect, &collected, skipped);
}

static bool rejects(const std::string& data) {
    Collected collected;
    return migrate(data, collected) == ImportResult::Invalid && collected.count == 0;
}

static bool imports(const std::string& data, int count) {
    Collected collected;
    return migrate(data, collected) == ImportResult::Ok && collected.count == count;
}

static void testProtobuf() {
    const std::string good = field(1, ENTRY);
    assert(imports(base64(good), 1));
    // A field number that only equals 1 after being cut to 32 bits
    const std::string aliased = std::string("\x8a\x80\x80\x80\x80\x01", 6) + good.substr(1);
    assert(rejects(base64(aliased)));
    assert(rejects(base64(good + std::string("\x02\x00", 2))));
    // Unknown fields are skipped
    assert(imports(base64(good + varint(9, 1)), 1));
    // The largest 64 bit value, and one bit more
    assert(imports(base64(good + "\x10" + std::string(9, '\xff') + "\x01"), 1));
    assert(rejects(base64(good + "\x10" + std::string(9, '\xff') + "\x02")));
    // A known field of the wrong wire type, behind a good entry
    assert(rejects(base64(good + field(1, ENTRY + field(4, "x")))));
    assert(rejects(base64(good + field(1, ENTRY + field(5, "x")))));
    assert(rejects(base64(good + field(1, ENTRY + field(6, "x")))));
    assert(rejects(base64(good + field(1, field(1, "foobar") + varint(2, 1)))));
    assert(rejects(base64(good + field(1, ENTRY + varint(3, 1)))));
    assert(rejects(base64(good + field(1, varint(1, 1) + field(2, "alice")))));
    assert(rejects(base64(good + varint(1, 1))));
    // HOTP and types that don't exist
    assert(imports(base64(field(1, ENTRY + varint(6, 0))), 1));
    assert(imports(base64(field(1, ENTRY + varint(6, 1))), 0));
    assert(imports(base64(field(1, ENTRY + varint(6, 3))), 0));
}

static void testBase64() {
    // Lengths of 14, 15 and 16 bytes end in one, no and two padding characters
    const std::string one = field(1, field(1, "foobar") + field(2, "ab"));
    const std::string none = field(1, field(1, "foobar") + field(2, "abc"));
    const std::string two = field(1, field(1, "foobar") + field(2, "abcd"));
    for (const auto& data : { one, none, two }) {
        std::string encoded = base64(data);
        assert(imports(encoded, 1));
        while (encoded.back() == '=') encoded.pop_back();
        assert(imports(encoded, 1));
    }
    assert(rejects(base64(none) + "!"));
    assert(rejects(base64(none) + "A"));
    assert(rejects(base64(none) + "="));
    assert(rejects(base64(two) + "AAAA"));
    assert(rejects(base64(two) + "!"));
    assert(rejects(base64(two).substr(0, base64(two).size() - 1)));
    // Bits that no byte uses must be zero
    std::string dirty = base64(two);
    dirty[dirty.size() - 3]++;
    assert(rejects(dirty));
}

static void testLongNames() {
    Collected collected;
    const std::string label = std::string(94, 'a') + "\xc3\xa9";
    assert(migrate(base64(field(1, field(1, "foobar") + field(2, label))), collected) == ImportResult::Ok);
    assert(collected.count == 1 && strlen(collected.accounts[0].name) == 94);
    // Leading spaces don't count towards the limit
    collected = {};
    assert(migrate(base64(field(1, field(1, "foobar") + field(2, std::string(200, ' ') + "bob"))), collected) == ImportResult::Ok);
    assert(std::string(collected.accounts[0].name) == "bob");
    collected = {};
    const std::string accented = std::string(90, 'a') + "\xC3\xA9";
    assert(migrate(base64(field(1, field(1, "foobar") + field(2, std::string(100, ' ') + accented))), collected) == ImportResult::Ok);
    assert(std::string(collected.accounts[0].name) == accented);
}

/** A link cuts long texts as a transfer code does. */
static void testLongLinkNames() {
    Account account;
    const std::string query = "?secret=MZXW6YTBOI";
    const std::string split = std::string(94, 'a') + "%C3%A9";
    assert(importUri(("otpauth://totp/" + split + std::string(200, 'b') + query).c_str(), account) == ImportResult::Ok);
    assert(std::string(account.name) == std::string(94, 'a'));
    assert(importUri(("otpauth://totp/bob" + query + "&issuer=" + split + std::string(200, 'b')).c_str(), account) == ImportResult::Ok);
    assert(std::string(account.name) == std::string(94, 'a'));
    // Leading spaces don't count towards the limit
    std::string spaces;
    for (int i = 0; i < 100; i++) spaces += "%20";
    assert(importUri(("otpauth://totp/" + spaces + spaces + "bob" + query).c_str(), account) == ImportResult::Ok);
    assert(std::string(account.name) == "bob");
    assert(importUri(("otpauth://totp/" + spaces + std::string(90, 'a') + "%C3%A9" + query).c_str(), account) == ImportResult::Ok);
    assert(std::string(account.name) == std::string(90, 'a') + "\xC3\xA9");
    // What is cut off must still be valid
    assert(importUri(("otpauth://totp/" + std::string(300, 'a') + "%zz" + query).c_str(), account) == ImportResult::Invalid);
    // A secret is never cut
    assert(importUri(("otpauth://totp/bob?secret=" + std::string(400, 'A')).c_str(), account) == ImportResult::Invalid);
}

static void testFindNumber() {
    uint32_t value = 0;
    assert(findNumber("w=640&h=480", "w", 21, 640, value) && value == 640);
    assert(findNumber("w=640&h=480", "h", 21, 640, value) && value == 480);
    assert(findNumber("tw=300&w=100", "w", 21, 640, value) && value == 100);
    assert(!findNumber("tw=300", "w", 21, 640, value));
    assert(!findNumber("w=641", "w", 21, 640, value));
    assert(!findNumber("w=99999999999999999999", "w", 21, 640, value));
    assert(!findNumber("w=-30", "w", 21, 640, value));
    assert(!findNumber("w=", "w", 21, 640, value));
    assert(!findNumber("", "w", 21, 640, value));
}

static void testEncodedOptions() {
    Account account;
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&digits=%38&period=%360&algorithm=SHA%32%356", account) == ImportResult::Ok);
    assert(account.digits == 8 && account.period == 60 && account.algorithm == Algorithm::Sha256);
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&digits=%3", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&period=%zz", account) == ImportResult::Invalid);
    assert(importUri("otpauth://totp/bob?secret=MZXW6YTBOI&algorithm=%4d%445", account) == ImportResult::Unsupported);
}

static void testText() {
    Collected collected;
    int skipped = 0;
    assert(importText("work", "MZXW6YTBOI", collect, &collected, skipped) == ImportResult::Ok);
    assert(importText("", "  otpauth://totp/bob?secret=MZXW6YTBOI \r\n", collect, &collected, skipped) == ImportResult::Ok);
    assert(collected.count == 2);
    assert(strcmp(collected.accounts[0].name, "work") == 0 && strcmp(collected.accounts[1].name, "bob") == 0);
    assert(importText("", "MZXW6YTBOI", collect, &collected, skipped) == ImportResult::Invalid);
    assert(importText("x", "", collect, &collected, skipped) == ImportResult::Invalid);
    assert(collected.count == 2);
}

int main() {
    testText();
    testProtobuf();
    testBase64();
    testLongNames();
    testLongLinkNames();
    testFindNumber();
    testEncodedOptions();
    testBase32();
    testTotp();
    testUri();
    testMigration();
    puts("CodeTests passed");
    return 0;
}
