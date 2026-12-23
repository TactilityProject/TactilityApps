// SPDX-License-Identifier: GPL-3.0-or-later
#include <nfc/mifare.h>
#include <nfc/ndef.h>
#include <nfc/tag.h>

#include <tactility/device.h>
#include <tactility/drivers/nfc.h>
#include <tactility/time.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

constexpr int EXIT_OK = 0;
constexpr int EXIT_FAILED = 1;
constexpr int EXIT_USAGE = 2;
constexpr int EXIT_INTERRUPTED = 130;

constexpr uint32_t TECHNOLOGIES = NFC_TECHNOLOGY_ISO14443A | NFC_TECHNOLOGY_FELICA | NFC_TECHNOLOGY_ISO15693;
constexpr uint32_t SCAN_PAUSE_MS = 200;
/** The reader can miss a command now and then */
constexpr int MAX_READER_FAILURES = 3;
constexpr uint32_t READ_TIMEOUT_MS = 20;

constexpr size_t MIN_PASSWORD_LENGTH = 8;
constexpr size_t MAX_PASSWORD_LENGTH = 63;

static volatile sig_atomic_t interrupted = 0;

/** Too large for the stack */
struct Session {
    Device* reader = nullptr;
    NfcTag tag {};
    /** The message to write */
    uint8_t message[NFC_TAG_NDEF_MAX_LENGTH] {};
    size_t messageLength = 0;
    /** Whether writing to writtenTag has started */
    bool writeStarted = false;
    NfcTag writtenTag {};
    /** The message that was read */
    uint8_t received[NFC_TAG_NDEF_MAX_LENGTH] {};
    size_t receivedLength = 0;
    char text[NFC_TAG_NDEF_MAX_LENGTH + 32] {};
    NfcMifareSector sector {};
};

/** What to do with a tag. @return ERROR_TIMEOUT or ERROR_IO to try again when the tag is found again */
using TagAction = error_t (*)(Session& session);

static void onInterrupt(int) {
    interrupted = 1;
}

static void printUsage() {
    printf(
        "Usage: nfc [-t <seconds>] <command>\n"
        "\n"
        "  info                          Show the reader and what it supports\n"
        "  scan                          Show the type and UID of a tag\n"
        "  read                          Show the content of a tag\n"
        "  write text <text>             Replace the content of a tag\n"
        "  write uri <uri>\n"
        "  write wifi <name> [password]\n"
        "  erase                         Remove the content of a tag\n"
        "  dump                          Show the raw data of a tag\n"
        "\n"
        "Commands wait for a tag until Ctrl+C, or for the time of -t.\n"
        "Put text with spaces between quotes.\n"
    );
}

/* ── Output ───────────────────────────────────────────────────────── */

/** Prints text from a tag without its control characters, which could change the terminal */
static void printText(const char* text) {
    for (const auto* c = reinterpret_cast<const uint8_t*>(text); *c != 0; c++) {
        const bool isControl = (*c < 0x20 && *c != '\n') || *c == 0x7F;
        const bool isEncodedControl = c[0] == 0xC2 && c[1] >= 0x80 && c[1] < 0xA0;
        if (isEncodedControl) c++;
        putchar(isControl || isEncodedControl ? '.' : *c);
    }
}

static void printHex(const uint8_t* bytes, size_t length) {
    for (size_t i = 0; i < length; i++) {
        printf(i > 0 && i % 4 == 0 ? " %02X" : "%02X", bytes[i]);
    }
    printf("\n");
}

static void printTag(const NfcTag& tag, const char* name) {
    printf("%s\nUID: ", name);
    for (size_t i = 0; i < tag.uid_length; i++) printf(i > 0 ? ":%02X" : "%02X", tag.uid[i]);
    printf("\n");
    if (tag.technology == NFC_TECHNOLOGY_ISO14443A) {
        printf("ATQA: %02X%02X, SAK: %02X\n", tag.atqa[1], tag.atqa[0], tag.sak);
    }
}

/* ── Actions ──────────────────────────────────────────────────────── */

static error_t scanTag(Session& session) {
    NfcTagInfo info;
    const error_t error = nfc_tag_get_info(session.reader, &session.tag, &info);
    if (error != ERROR_NONE) return error;
    printTag(session.tag, info.name);
    if (info.supports_ndef) {
        printf("Capacity: %u bytes%s\n", static_cast<unsigned>(info.capacity), info.writable ? "" : ", read-only");
    }
    return ERROR_NONE;
}

static void printRecord(Session& session, const NdefRecord& record) {
    char* text = session.text;
    text[0] = '\0';
    error_t error = ERROR_NONE;
    switch (record.kind) {
        case NDEF_RECORD_EMPTY:
            printf("Empty\n");
            return;
        case NDEF_RECORD_TEXT:
            printf("Text: ");
            error = ndef_get_text(&record, text, sizeof(session.text));
            break;
        case NDEF_RECORD_URI:
            printf("Link: ");
            error = ndef_get_uri(&record, text, sizeof(session.text));
            break;
        case NDEF_RECORD_WIFI: {
            NdefWifi wifi;
            printf("Wi-Fi network: ");
            error = ndef_get_wifi(&record, &wifi);
            if (error != ERROR_NONE) break;
            printText(wifi.ssid);
            if (wifi.password[0] != '\0') {
                printf("\nPassword: ");
                printText(wifi.password);
            }
            printf("\n");
            return;
        }
        case NDEF_RECORD_OTHER:
            snprintf(text, sizeof(session.text), "%.*s", static_cast<int>(record.type_length), reinterpret_cast<const char*>(record.type));
            printText(text);
            printf(": %u bytes\n", static_cast<unsigned>(record.payload_length));
            return;
    }
    if (error == ERROR_NONE) {
        printText(text);
    } else {
        printf("(can't be shown)");
    }
    printf("\n");
}

static error_t readTag(Session& session) {
    error_t error = nfc_tag_read_ndef(session.reader, &session.tag, session.received, sizeof(session.received), &session.receivedLength);
    if (error == ERROR_NOT_FOUND) {
        printf("Empty\n");
        return ERROR_NONE;
    }
    if (error != ERROR_NONE) return error;

    size_t offset = 0;
    NdefRecord record;
    while ((error = ndef_read_record(session.received, session.receivedLength, &offset, &record)) == ERROR_NONE) {
        printRecord(session, record);
    }
    return error == ERROR_NOT_FOUND ? ERROR_NONE : ERROR_INVALID_ARGUMENT;
}

/** Writes the message and reads it back. Only tries again with the same tag. */
static error_t writeTag(Session& session) {
    const bool isSameTag = session.tag.uid_length == session.writtenTag.uid_length &&
        memcmp(session.tag.uid, session.writtenTag.uid, session.tag.uid_length) == 0;
    if (session.writeStarted && !isSameTag) return ERROR_RESOURCE;
    session.writeStarted = true;
    session.writtenTag = session.tag;
    error_t error = nfc_tag_write_ndef(session.reader, &session.tag, session.message, session.messageLength);
    if (error == ERROR_NONE) {
        error = nfc_tag_read_ndef(session.reader, &session.tag, session.received, sizeof(session.received), &session.receivedLength);
    }
    if (error != ERROR_NONE) return error;
    if (session.receivedLength != session.messageLength || memcmp(session.received, session.message, session.messageLength) != 0) return ERROR_IO;
    printf("The tag was written\n");
    return ERROR_NONE;
}

static error_t dumpMifare(Session& session) {
    const uint8_t count = nfc_mifare_get_sector_count(&session.tag);
    for (uint8_t i = 0; i < count && interrupted == 0; i++) {
        const NfcMifareSector& sector = session.sector;
        const error_t error = nfc_mifare_read_sector(session.reader, &session.tag, i, &session.sector);
        if (error == ERROR_NOT_ALLOWED) {
            printf("Sector %u: protected with its own keys\n", i);
            continue;
        }
        if (error != ERROR_NONE) return error;
        printf("Sector %u, key %c: ", i, sector.key_type == NFC_MIFARE_KEY_A ? 'A' : 'B');
        printHex(sector.key, sizeof(sector.key));
        for (unsigned block = 0; block < sector.block_count; block++) {
            printf("%3u: ", sector.first_block + block);
            if ((sector.blocks_read & (1U << block)) != 0) {
                printHex(sector.data[block], NFC_MIFARE_BLOCK_LENGTH);
            } else {
                printf("protected\n");
            }
        }
    }
    return ERROR_NONE;
}

static error_t dumpType2(Session& session) {
    constexpr uint8_t commandRead = 0x30;
    constexpr unsigned pagesPerRead = 4;
    constexpr unsigned pageLength = 4;
    // The capability container is in page 3 and tells how large the data after it is
    unsigned pageCount = 16;
    for (unsigned page = 0; page < pageCount && interrupted == 0; page += pagesPerRead) {
        const uint8_t request[] = { commandRead, static_cast<uint8_t>(page) };
        uint8_t data[pagesPerRead * pageLength];
        size_t length = 0;
        const error_t error = nfc_transceive(session.reader, request, sizeof(request), data, sizeof(data), &length, READ_TIMEOUT_MS);
        if (error != ERROR_NONE) return error;
        if (length != sizeof(data)) return ERROR_IO;
        if (page == 0 && data[12] == 0xE1) pageCount = data[14] * 2U + 4 < 256 ? data[14] * 2U + 4 : 256;
        for (unsigned i = 0; i < pagesPerRead && page + i < pageCount; i++) {
            printf("%3u: ", page + i);
            printHex(data + i * pageLength, pageLength);
        }
    }
    return ERROR_NONE;
}

static error_t dumpIso15693(Session& session) {
    constexpr uint8_t flagsHighDataRate = 0x02;
    constexpr uint8_t commandReadBlock = 0x20;
    constexpr uint8_t responseError = 0x01;
    for (unsigned block = 0; block < 256 && interrupted == 0; block++) {
        const uint8_t request[] = { flagsHighDataRate, commandReadBlock, static_cast<uint8_t>(block) };
        // The flags and the largest block
        uint8_t data[1 + 32];
        size_t length = 0;
        const error_t error = nfc_transceive(session.reader, request, sizeof(request), data, sizeof(data), &length, READ_TIMEOUT_MS);
        // Tags report an error for a block that they don't have, or don't answer
        const bool isRefused = error == ERROR_NONE && length > 0 && (data[0] & responseError) != 0;
        if (block > 0 && (isRefused || error == ERROR_TIMEOUT)) return ERROR_NONE;
        if (isRefused) return ERROR_NOT_ALLOWED;
        if (error != ERROR_NONE) return error;
        if (length < 2) return ERROR_IO;
        printf("%3u: ", block);
        printHex(data + 1, length - 1);
    }
    return ERROR_NONE;
}

static error_t dumpTag(Session& session) {
    NfcTagInfo info;
    const error_t error = nfc_tag_get_info(session.reader, &session.tag, &info);
    if (error != ERROR_NONE) return error;
    printTag(session.tag, info.name);
    if (nfc_mifare_get_sector_count(&session.tag) > 0) return dumpMifare(session);
    if (session.tag.technology == NFC_TECHNOLOGY_ISO15693) return dumpIso15693(session);
    if (session.tag.technology == NFC_TECHNOLOGY_ISO14443A && session.tag.sak == 0) return dumpType2(session);
    return ERROR_NOT_SUPPORTED;
}

/* ── Commands ─────────────────────────────────────────────────────── */

static const char* getErrorText(error_t error) {
    switch (error) {
        case ERROR_NOT_SUPPORTED: return "this type of tag isn't supported";
        case ERROR_NOT_ALLOWED: return "this tag is read-only or protected";
        case ERROR_BUFFER_OVERFLOW: return "the content doesn't fit";
        case ERROR_INVALID_ARGUMENT: return "the content of this tag is damaged";
        case ERROR_RESOURCE: return "this is another tag, and writing to the first one didn't finish";
        default: return error_to_string(error);
    }
}

static int showReader(Session& session) {
    uint32_t technologies = 0;
    const error_t error = nfc_get_technologies(session.reader, &technologies);
    if (error != ERROR_NONE) {
        printf("error: %s\n", error_to_string(error));
        return EXIT_FAILED;
    }
    printf("Reader: %s\nTags:", session.reader->name);
    if ((technologies & NFC_TECHNOLOGY_ISO14443A) != 0) printf(" ISO14443A");
    if ((technologies & NFC_TECHNOLOGY_FELICA) != 0) printf(" FeliCa");
    if ((technologies & NFC_TECHNOLOGY_ISO15693) != 0) printf(" ISO15693");
    printf("\n");
    return EXIT_OK;
}

/** @param[in] timeoutMs how long to wait for a tag, or 0 to wait until Ctrl+C */
static int runWithTag(Session& session, TagAction action, uint32_t timeoutMs) {
    printf("Hold a tag against the reader\n");
    fflush(stdout);
    int failures = 0;
    bool fieldEnabled = false;
    const size_t startTime = get_millis();
    while (interrupted == 0) {
        error_t error = ERROR_NONE;
        if (!fieldEnabled) error = nfc_set_field_enabled(session.reader, true);
        fieldEnabled = error == ERROR_NONE;
        if (fieldEnabled) error = nfc_detect(session.reader, TECHNOLOGIES, &session.tag);
        // The handler of Ctrl+C only runs during a libc call
        usleep(0);
        if (interrupted != 0) break;

        if (error == ERROR_NONE) {
            failures = 0;
            error = action(session);
            if (interrupted != 0) break;
            const bool isTagGone = error == ERROR_TIMEOUT || error == ERROR_IO || error == ERROR_INVALID_STATE || error == ERROR_NOT_FOUND;
            if (!isTagGone) {
                if (error == ERROR_NONE) return EXIT_OK;
                printf("error: %s\n", getErrorText(error));
                return EXIT_FAILED;
            }
            printf("Lost the tag, hold it still\n");
            fflush(stdout);
            // Another app that uses the reader can turn the field off
            if (error == ERROR_INVALID_STATE) fieldEnabled = false;
        } else if (error == ERROR_INVALID_STATE && device_is_ready(session.reader)) {
            fieldEnabled = false;
        } else if (error != ERROR_NOT_FOUND) {
            fieldEnabled = false;
            if (++failures >= MAX_READER_FAILURES) {
                printf("error: the NFC reader doesn't respond\n");
                return EXIT_FAILED;
            }
        } else {
            failures = 0;
        }
        if (timeoutMs != 0 && get_millis() - startTime >= timeoutMs) {
            printf("error: no tag found\n");
            return EXIT_FAILED;
        }
        usleep(SCAN_PAUSE_MS * 1000);
    }
    return EXIT_INTERRUPTED;
}

/** Creates the message for the arguments after "write". @return EXIT_OK or the exit code */
static int createMessage(Session& session, int count, char* arguments[]) {
    const char* kind = count > 0 ? arguments[0] : "";
    error_t error;
    if (strcmp(kind, "text") == 0 && count == 2) {
        error = ndef_create_text(arguments[1], session.message, sizeof(session.message), &session.messageLength);
    } else if (strcmp(kind, "uri") == 0 && count == 2) {
        const bool hasScheme = strchr(arguments[1], ':') != nullptr;
        const int length = snprintf(session.text, sizeof(session.text), "%s%s", hasScheme ? "" : "https://", arguments[1]);
        const bool fits = length >= 0 && static_cast<size_t>(length) < sizeof(session.text);
        error = fits ? ndef_create_uri(session.text, session.message, sizeof(session.message), &session.messageLength) : ERROR_BUFFER_OVERFLOW;
    } else if (strcmp(kind, "wifi") == 0 && (count == 2 || count == 3)) {
        NdefWifi wifi {};
        const char* password = count == 3 ? arguments[2] : "";
        const size_t passwordLength = strlen(password);
        if (arguments[1][0] == '\0' || strlen(arguments[1]) >= sizeof(wifi.ssid)) {
            printf("error: the network name must have 1 to %u bytes\n", static_cast<unsigned>(sizeof(wifi.ssid) - 1));
            return EXIT_USAGE;
        }
        if (passwordLength > MAX_PASSWORD_LENGTH || (passwordLength > 0 && passwordLength < MIN_PASSWORD_LENGTH)) {
            printf("error: the password must have 8 to 63 characters\n");
            return EXIT_USAGE;
        }
        strcpy(wifi.ssid, arguments[1]);
        strcpy(wifi.password, password);
        error = ndef_create_wifi(&wifi, session.message, sizeof(session.message), &session.messageLength);
    } else {
        printUsage();
        return EXIT_USAGE;
    }
    if (error == ERROR_NONE) return EXIT_OK;
    printf("error: %s\n", getErrorText(error));
    return EXIT_FAILED;
}

static int run(Session& session, int count, char* arguments[]) {
    uint32_t timeoutMs = 0;
    if (count >= 2 && strcmp(arguments[0], "-t") == 0) {
        constexpr long maxSeconds = 24 * 60 * 60;
        char* end = nullptr;
        const long seconds = strtol(arguments[1], &end, 10);
        if (end == arguments[1] || *end != '\0' || seconds < 1 || seconds > maxSeconds) {
            printf("error: the time must be 1 to %ld seconds\n", maxSeconds);
            return EXIT_USAGE;
        }
        timeoutMs = static_cast<uint32_t>(seconds) * 1000;
        count -= 2;
        arguments += 2;
    }

    const char* command = count > 0 ? arguments[0] : "";
    TagAction action = nullptr;
    const bool isInfo = strcmp(command, "info") == 0 && count == 1;
    if (strcmp(command, "write") == 0) {
        const int result = createMessage(session, count - 1, arguments + 1);
        if (result != EXIT_OK) return result;
        action = writeTag;
    } else if (count == 1) {
        if (strcmp(command, "scan") == 0) action = scanTag;
        if (strcmp(command, "read") == 0) action = readTag;
        if (strcmp(command, "dump") == 0) action = dumpTag;
        if (strcmp(command, "erase") == 0) {
            ndef_create_empty(session.message, sizeof(session.message), &session.messageLength);
            action = writeTag;
        }
    }
    if (action == nullptr && !isInfo) {
        printUsage();
        return EXIT_USAGE;
    }

    if (device_get_first_active_by_type(&NFC_TYPE, &session.reader) != ERROR_NONE) {
        printf("error: no NFC reader found\n");
        return EXIT_FAILED;
    }
    int result;
    if (isInfo) {
        result = showReader(session);
    } else {
        // The default action ends the app without turning the field off
        signal(SIGINT, onInterrupt);
        signal(SIGTERM, onInterrupt);
        result = runWithTag(session, action, timeoutMs);
        const error_t error = nfc_set_field_enabled(session.reader, false);
        if (error != ERROR_NONE) {
            printf("error: the reader can't be turned off: %s\n", error_to_string(error));
            if (result == EXIT_OK) result = EXIT_FAILED;
        }
    }
    device_put(session.reader);
    return result;
}

extern "C" int main(int argc, char* argv[]) {
    interrupted = 0;
    auto* session = new Session();
    const int result = run(*session, argc - 1, argv + 1);
    delete session;
    return result;
}
