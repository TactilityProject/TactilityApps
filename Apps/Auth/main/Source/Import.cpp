// SPDX-License-Identifier: GPL-3.0-or-later
#include "Import.h"

#include <stdio.h>
#include <string.h>

#include "Base32.h"
#include "Memory.h"

namespace auth {

namespace {

constexpr size_t LINK_MAX = 8192;
constexpr uint64_t FIELD_NUMBER_MAX = (1u << 29) - 1;
constexpr char TOTP_PREFIX[] = "otpauth://totp/";
constexpr char HOTP_PREFIX[] = "otpauth://hotp/";
constexpr char MIGRATION_PREFIX[] = "otpauth-migration://offline?";

bool startsWith(const char* text, const char* prefix) {
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/**
 * @param[in] cut drop leading spaces and keep the start of a result that doesn't fit
 * @return the decoded length, or -1 on a broken escape, a zero byte or, without cut, a result that doesn't fit
 */
int percentDecode(const char* text, size_t length, bool plusIsSpace, char* out, size_t capacity, bool cut = false) {
    size_t written = 0;
    for (size_t i = 0; i < length; i++) {
        char c = text[i];
        if (c == '%') {
            if (i + 2 >= length) return -1;
            const int high = hexValue(text[i + 1]);
            const int low = hexValue(text[i + 2]);
            if (high < 0 || low < 0 || (high == 0 && low == 0)) return -1;
            c = static_cast<char>(high * 16 + low);
            i += 2;
        } else if (c == '+' && plusIsSpace) {
            c = ' ';
        }
        if (cut && written == 0 && c == ' ') continue;
        if (written + 1 >= capacity) {
            if (!cut) return -1;
            continue;
        }
        out[written++] = c;
    }
    out[written] = '\0';
    return static_cast<int>(written);
}

/** Finds the value of a query parameter. @return nullptr when it's absent */
const char* findParameter(const char* query, const char* name, size_t& length) {
    const size_t nameLength = strlen(name);
    while (*query != '\0') {
        const char* end = strchr(query, '&');
        const size_t size = end != nullptr ? static_cast<size_t>(end - query) : strlen(query);
        if (size > nameLength && query[nameLength] == '=' && strncmp(query, name, nameLength) == 0) {
            length = size - nameLength - 1;
            return query + nameLength + 1;
        }
        query += end != nullptr ? size + 1 : size;
    }
    return nullptr;
}

/** Sets the name to "issuer:label", without outer spaces and cut at a UTF-8 character boundary. */
bool setName(Account& account, const char* issuer, const char* label) {
    while (*label == ' ') label++;
    if (*label == '\0') return false;
    char name[4 * NAME_SIZE];
    if (issuer[0] != '\0' && strchr(label, ':') == nullptr) {
        snprintf(name, sizeof(name), "%s:%s", issuer, label);
    } else {
        snprintf(name, sizeof(name), "%s", label);
    }
    size_t length = strlen(name);
    if (length >= NAME_SIZE) {
        length = NAME_SIZE - 1;
        while (length > 0 && (static_cast<uint8_t>(name[length]) & 0xC0) == 0x80) length--;
    }
    while (length > 0 && name[length - 1] == ' ') length--;
    memcpy(account.name, name, length);
    account.name[length] = '\0';
    return length > 0;
}

bool setSecret(Account& account, const char* base32) {
    size_t length = 0;
    if (!decodeBase32(base32, account.secret, SECRET_MAX, length)) return false;
    account.secretLength = static_cast<uint8_t>(length);
    return true;
}

bool parseNumber(const char* text, size_t length, uint32_t minimum, uint32_t maximum, uint32_t& value) {
    if (length == 0 || length > 6) return false;
    value = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + static_cast<uint32_t>(text[i] - '0');
    }
    return value >= minimum && value <= maximum;
}

int base64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

/** Decodes in place. @return false when the text isn't Base64 as a whole */
bool base64Decode(uint8_t* data, size_t& length) {
    size_t symbols = length;
    while (symbols > 0 && data[symbols - 1] == '=') symbols--;
    const size_t padding = length - symbols;
    if (padding > 2 || (padding > 0 && length % 4 != 0) || symbols % 4 == 1) return false;

    uint32_t buffer = 0;
    int bits = 0;
    size_t written = 0;
    for (size_t i = 0; i < symbols; i++) {
        const int value = base64Value(static_cast<char>(data[i]));
        if (value < 0) return false;
        buffer = (buffer << 6) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            data[written++] = static_cast<uint8_t>(buffer >> bits);
        }
    }
    if ((buffer & ((1u << bits) - 1)) != 0) return false;
    length = written;
    return written > 0;
}

struct Field {
    uint32_t number;
    bool delimited;
    uint64_t value;
    const uint8_t* bytes;
    size_t length;
};

bool readVarint(const uint8_t*& position, const uint8_t* end, uint64_t& value) {
    value = 0;
    for (int shift = 0; shift < 64 && position < end; shift += 7) {
        const uint8_t byte = *position++;
        // Only one bit of the tenth byte fits
        if (shift == 63 && (byte & 0x7f) > 1) return false;
        value |= static_cast<uint64_t>(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) return true;
    }
    return false;
}

/** Reads one protobuf field of the varint or length delimited type. */
bool readField(const uint8_t*& position, const uint8_t* end, Field& field) {
    uint64_t tag = 0;
    if (!readVarint(position, end, tag)) return false;
    const uint64_t number = tag >> 3;
    if (number == 0 || number > FIELD_NUMBER_MAX) return false;
    field = { static_cast<uint32_t>(number), (tag & 7) == 2, 0, nullptr, 0 };
    if ((tag & 7) == 0) return readVarint(position, end, field.value);
    if (!field.delimited) return false;
    uint64_t length = 0;
    if (!readVarint(position, end, length) || length > static_cast<uint64_t>(end - position)) return false;
    field.bytes = position;
    field.length = static_cast<size_t>(length);
    position += field.length;
    return true;
}

/** Copies the start of a text, without leading spaces. */
void copyText(const Field& field, char* out, size_t capacity) {
    size_t start = 0;
    while (start < field.length && field.bytes[start] == ' ') start++;
    const size_t left = field.length - start;
    const size_t length = left < capacity ? left : capacity - 1;
    if (length > 0) memcpy(out, field.bytes + start, length);
    out[length] = '\0';
}

ImportResult readEntry(const uint8_t* position, size_t size, Account& account) {
    const uint8_t* end = position + size;
    // Longer than a name, so setName() is the one that cuts at a character boundary
    char label[2 * NAME_SIZE] = {};
    char issuer[2 * NAME_SIZE] = {};
    uint64_t algorithm = 1, digits = 1, type = 2;
    Field secret = {};
    while (position < end) {
        Field field;
        if (!readField(position, end, field)) return ImportResult::Invalid;
        // Secret and texts are length delimited, the settings are numbers
        if (field.number <= 6 && field.delimited != (field.number <= 3)) return ImportResult::Invalid;
        switch (field.number) {
            case 1: secret = field; break;
            case 2: copyText(field, label, sizeof(label)); break;
            case 3: copyText(field, issuer, sizeof(issuer)); break;
            case 4: algorithm = field.value; break;
            case 5: digits = field.value; break;
            case 6: type = field.value; break;
            default: break;
        }
    }
    // Zero means unspecified, which is SHA1, 6 digits and TOTP
    if ((type != 0 && type != 2) || algorithm > 3 || digits > 2) return ImportResult::Unsupported;
    if (secret.length == 0 || secret.length > SECRET_MAX) return ImportResult::Unsupported;
    memcpy(account.secret, secret.bytes, secret.length);
    account.secretLength = static_cast<uint8_t>(secret.length);
    account.algorithm = algorithm == 2 ? Algorithm::Sha256 : algorithm == 3 ? Algorithm::Sha512 : Algorithm::Sha1;
    account.digits = digits == 2 ? 8 : 6;
    account.period = 30;
    return setName(account, issuer, label[0] != '\0' ? label : issuer) ? ImportResult::Ok : ImportResult::Unsupported;
}

/** Walks the payload. Without a sink it only checks that all of it parses. */
bool walkPayload(const uint8_t* position, size_t size, AccountSink sink, void* context, int& skipped) {
    const uint8_t* end = position + size;
    while (position < end) {
        Field field;
        if (!readField(position, end, field)) return false;
        if (field.number != 1) continue;
        if (!field.delimited) return false;
        Account account;
        const ImportResult result = readEntry(field.bytes, field.length, account);
        if (result == ImportResult::Invalid) return false;
        if (sink != nullptr) {
            if (result == ImportResult::Ok) sink(account, context);
            else skipped++;
        }
        crypto_wipe(&account, sizeof(account));
    }
    return true;
}

ImportResult importMigration(const char* query, AccountSink sink, void* context, int& skipped) {
    size_t length = 0;
    const char* value = findParameter(query, "data", length);
    if (value == nullptr || length == 0 || length > LINK_MAX) return ImportResult::Invalid;
    SecureBytes data(length + 1);
    if (data.data() == nullptr) return ImportResult::Invalid;
    const int decoded = percentDecode(value, length, false, reinterpret_cast<char*>(data.data()), data.size());
    if (decoded < 0) return ImportResult::Invalid;
    size_t size = static_cast<size_t>(decoded);
    if (!base64Decode(data.data(), size)) return ImportResult::Invalid;
    if (!walkPayload(data.data(), size, nullptr, nullptr, skipped)) return ImportResult::Invalid;
    walkPayload(data.data(), size, sink, context, skipped);
    return ImportResult::Ok;
}

}

bool findNumber(const char* query, const char* name, uint32_t minimum, uint32_t maximum, uint32_t& value) {
    size_t length = 0;
    const char* text = findParameter(query, name, length);
    return text != nullptr && parseNumber(text, length, minimum, maximum, value);
}

ImportResult importSecret(const char* name, const char* secret, Account& account) {
    account = Account();
    if (!setName(account, "", name) || !setSecret(account, secret)) return ImportResult::Invalid;
    return ImportResult::Ok;
}

ImportResult importUri(const char* uri, Account& account) {
    account = Account();
    if (startsWith(uri, HOTP_PREFIX)) return ImportResult::Unsupported;
    if (!startsWith(uri, TOTP_PREFIX)) return ImportResult::Invalid;

    const char* label = uri + strlen(TOTP_PREFIX);
    const char* query = strchr(label, '?');
    if (query == nullptr) return ImportResult::Invalid;
    // Longer than a name, so setName() is the one that cuts at a character boundary
    char decodedLabel[2 * NAME_SIZE];
    if (percentDecode(label, static_cast<size_t>(query - label), false, decodedLabel, sizeof(decodedLabel), true) < 0) {
        return ImportResult::Invalid;
    }
    query++;

    size_t length = 0;
    const char* value = findParameter(query, "secret", length);
    char secret[2 * SECRET_MAX + 8];
    const bool hasSecret = value != nullptr && percentDecode(value, length, true, secret, sizeof(secret)) >= 0 &&
        setSecret(account, secret);
    crypto_wipe(secret, sizeof(secret));
    if (!hasSecret) return ImportResult::Invalid;

    char issuer[2 * NAME_SIZE] = {};
    value = findParameter(query, "issuer", length);
    if (value != nullptr && percentDecode(value, length, true, issuer, sizeof(issuer), true) < 0) return ImportResult::Invalid;

    char option[16];
    bool broken = false;
    // Decoded value of an option, or nullptr when it's absent or broken
    auto findOption = [&](const char* name) -> const char* {
        value = findParameter(query, name, length);
        if (value == nullptr) return nullptr;
        broken = percentDecode(value, length, true, option, sizeof(option)) < 0;
        return broken ? nullptr : option;
    };
    if (const char* algorithm = findOption("algorithm")) {
        if (strcmp(algorithm, "SHA1") == 0) account.algorithm = Algorithm::Sha1;
        else if (strcmp(algorithm, "SHA256") == 0) account.algorithm = Algorithm::Sha256;
        else if (strcmp(algorithm, "SHA512") == 0) account.algorithm = Algorithm::Sha512;
        else return ImportResult::Unsupported;
    }
    if (broken) return ImportResult::Invalid;
    uint32_t number = 0;
    if (const char* digits = findOption("digits")) {
        if (!parseNumber(digits, strlen(digits), 6, 8, number)) return ImportResult::Invalid;
        account.digits = static_cast<uint8_t>(number);
    }
    if (broken) return ImportResult::Invalid;
    if (const char* period = findOption("period")) {
        if (!parseNumber(period, strlen(period), 1, 3600, number)) return ImportResult::Invalid;
        account.period = number;
    }
    if (broken) return ImportResult::Invalid;
    return setName(account, issuer, decodedLabel) ? ImportResult::Ok : ImportResult::Invalid;
}

ImportResult importLink(const char* link, AccountSink sink, void* context, int& skipped) {
    skipped = 0;
    if (startsWith(link, MIGRATION_PREFIX)) {
        return importMigration(link + strlen(MIGRATION_PREFIX), sink, context, skipped);
    }
    Account account;
    const ImportResult result = importUri(link, account);
    if (result == ImportResult::Ok) sink(account, context);
    crypto_wipe(&account, sizeof(account));
    return result;
}

ImportResult importText(const char* name, const char* value, AccountSink sink, void* context, int& skipped) {
    skipped = 0;
    while (*value == ' ' || *value == '\t' || *value == '\r' || *value == '\n') value++;
    size_t length = strlen(value);
    while (length > 0 && strchr(" \t\r\n", value[length - 1]) != nullptr) length--;
    if (length == 0 || length > LINK_MAX) return ImportResult::Invalid;
    SecureBytes copy(length + 1);
    if (copy.data() == nullptr) return ImportResult::Invalid;
    char* text = reinterpret_cast<char*>(copy.data());
    memcpy(text, value, length);
    text[length] = '\0';

    if (startsWith(text, "otpauth")) return importLink(text, sink, context, skipped);
    Account account;
    const ImportResult result = importSecret(name, text, account);
    if (result == ImportResult::Ok) sink(account, context);
    crypto_wipe(&account, sizeof(account));
    return result;
}

}
