// SPDX-License-Identifier: GPL-3.0-or-later
#include "NfcTool.h"

#include <lvgl/lvgl.h>

#include <tactility/device.h>
#include <tactility/drivers/nfc.h>
#include <tactility/log.h>

#include <cstring>

constexpr auto* TAG = "NfcTool";

constexpr uint32_t TECHNOLOGIES = NFC_TECHNOLOGY_ISO14443A | NFC_TECHNOLOGY_FELICA | NFC_TECHNOLOGY_ISO15693;
/** The time between two scans */
constexpr uint32_t SCAN_PAUSE_MS = 200;
/** The time between two sectors, so the user can still close the app or change the tab */
constexpr uint32_t SECTOR_PAUSE_MS = 10;
/** A tag at the edge of the field is missed now and then */
constexpr uint32_t MAX_MISSED_SCANS = 3;
/** The reader can miss a command now and then */
constexpr uint32_t MAX_READER_FAILURES = 3;
/** The first byte of the 4 byte UIDs that phones and passports make up each time */
constexpr uint8_t RANDOM_UID = 0x08;

static bool hasRandomUid(const NfcTag& tag) {
    return tag.technology == NFC_TECHNOLOGY_ISO14443A && tag.uid_length == 4 && tag.uid[0] == RANDOM_UID;
}

static bool isSameTag(const NfcTag& a, const NfcTag& b) {
    if (a.technology != b.technology || a.uid_length != b.uid_length) return false;
    if (memcmp(a.uid, b.uid, a.uid_length) == 0) return true;
    return hasRandomUid(a) && hasRandomUid(b) && a.sak == b.sak && memcmp(a.atqa, b.atqa, sizeof(a.atqa)) == 0;
}

static bool isTagGone(error_t error) {
    return error == ERROR_TIMEOUT || error == ERROR_IO || error == ERROR_NOT_FOUND || error == ERROR_INVALID_STATE;
}

static void setFieldEnabled(Context* ctx, bool enabled) {
    if (enabled == ctx->fieldEnabled) return;
    const error_t error = nfc_set_field_enabled(ctx->reader, enabled);
    if (error != ERROR_NONE) LOG_E(TAG, "Switching the reader failed: %s", error_to_string(error));
    // Turning it on or off is tried again after an error
    ctx->fieldEnabled = enabled == (error == ERROR_NONE);
}

/** Finds a reader, also one that is connected later on. @return false when there is none */
static bool updateReader(Context* ctx) {
    if (ctx->reader != nullptr && device_is_ready(ctx->reader)) return true;
    Device* reader = nullptr;
    if (device_get_first_active_by_type(&NFC_TYPE, &reader) != ERROR_NONE) reader = nullptr;
    if (reader == nullptr && ctx->reader == nullptr) return false;

    lvgl_lock();
    Device* previous = ctx->reader;
    ctx->reader = reader;
    ctx->readerFailed = false;
    ctx->hasDetails = false;
    nfcToolRender(ctx, false);
    lvgl_unlock();
    if (previous != nullptr) device_put(previous);
    ctx->fieldEnabled = false;
    ctx->tagPresent = false;
    ctx->readerFailures = 0;
    return reader != nullptr;
}

static void updateReaderFailed(Context* ctx, bool scanFailed) {
    ctx->readerFailures = scanFailed ? ctx->readerFailures + 1 : 0;
    const bool failed = ctx->readerFailures >= MAX_READER_FAILURES;
    lvgl_lock();
    if (ctx->readerFailed != failed) {
        ctx->readerFailed = failed;
        nfcToolRender(ctx, false);
    }
    lvgl_unlock();
}

/** Reads one sector of a MIFARE Classic tag. A sector that fails is read again on the next scan. */
static void readNextSector(Context* ctx) {
    const uint8_t count = nfc_mifare_get_sector_count(&ctx->scanned.tag);
    if (ctx->nextSector >= count) return;
    const error_t error = nfc_mifare_read_sector(ctx->reader, &ctx->scanned.tag, ctx->nextSector, &ctx->scannedSector);
    if (error == ERROR_NOT_SUPPORTED) {
        ctx->nextSector = count;
        lvgl_lock();
        ctx->sectorCount = 0;
        nfcToolRender(ctx, false);
        lvgl_unlock();
        return;
    }
    if (error != ERROR_NONE && error != ERROR_NOT_ALLOWED) return;
    ctx->nextSector++;
    lvgl_lock();
    ctx->sectors.push_back(ctx->scannedSector);
    nfcToolAppendSector(ctx);
    lvgl_unlock();
}

static bool isReadingSectors(const Context* ctx) {
    return ctx->tagPresent && ctx->nextSector < nfc_mifare_get_sector_count(&ctx->scanned.tag);
}

static void readTag(Context* ctx, const NfcTag& tag) {
    if (ctx->tagPresent && isSameTag(tag, ctx->scanned.tag)) {
        readNextSector(ctx);
        return;
    }

    TagDetails& scanned = ctx->scanned;
    ctx->tagPresent = false;
    scanned.tag = tag;
    scanned.messageLength = 0;
    if (nfc_tag_get_info(ctx->reader, &tag, &scanned.info) != ERROR_NONE) return;
    scanned.readError = nfc_tag_read_ndef(ctx->reader, &tag, scanned.message, sizeof(scanned.message), &scanned.messageLength);
    // An empty tag also reports that nothing was found
    if (scanned.readError != ERROR_NOT_FOUND && isTagGone(scanned.readError)) return;

    ctx->tagPresent = true;
    ctx->nextSector = 0;
    lvgl_lock();
    ctx->sectorCount = nfc_mifare_get_sector_count(&tag);
    ctx->sectors.clear();
    ctx->details = scanned;
    ctx->hasDetails = true;
    nfcToolRender(ctx, false);
    lvgl_unlock();
}

static WriteResult toWriteResult(error_t error) {
    switch (error) {
        case ERROR_NONE: return WriteResult::Written;
        case ERROR_NOT_ALLOWED: return WriteResult::ReadOnly;
        case ERROR_BUFFER_OVERFLOW: return WriteResult::TooLong;
        case ERROR_NOT_SUPPORTED: return WriteResult::NotSupported;
        default: return WriteResult::Failed;
    }
}

/** Writes the message and reads it back. A tag that can't be written is reported and the app waits for another one. */
static void writeTag(Context* ctx, const NfcTag& tag) {
    TagDetails& scanned = ctx->scanned;
    lvgl_lock();
    // The user can change the tab or cancel while the reader looks for a tag
    if (!ctx->armed || ctx->request == Request::Cancel) {
        lvgl_unlock();
        return;
    }
    const size_t length = ctx->messageLength;
    memcpy(scanned.message, ctx->message, length);
    lvgl_unlock();

    error_t error = nfc_tag_write_ndef(ctx->reader, &tag, scanned.message, length);
    if (error == ERROR_NONE) {
        size_t verifyLength = 0;
        error = nfc_tag_read_ndef(ctx->reader, &tag, ctx->verifyBuffer, sizeof(ctx->verifyBuffer), &verifyLength);
        if (error != ERROR_NONE || verifyLength != length || memcmp(ctx->verifyBuffer, scanned.message, length) != 0) {
            error = ERROR_IO;
        }
    }
    LOG_I(TAG, "Write: %s", error_to_string(error));

    lvgl_lock();
    // The result isn't shown after the user changed the tab
    if (!ctx->armed) {
        lvgl_unlock();
        return;
    }
    ctx->writeResult = toWriteResult(error);
    if (error == ERROR_NONE) {
        ctx->armed = false;
        nfcToolRender(ctx, true);
    } else {
        nfcToolUpdateStatus(ctx);
    }
    lvgl_unlock();
}

uint32_t nfcToolScan(Context* ctx) {
    lvgl_lock();
    const bool visible = ctx->page != nullptr;
    const bool reading = ctx->tab == TAB_READ;
    const bool writing = ctx->tab == TAB_WRITE && ctx->armed;
    // Reads the tag again when it isn't shown anymore
    if (!ctx->hasDetails) ctx->tagPresent = false;
    lvgl_unlock();

    if (!visible) {
        if (ctx->reader != nullptr) setFieldEnabled(ctx, false);
        return WAIT_FOREVER;
    }
    if (!updateReader(ctx)) return SCAN_PAUSE_MS;
    if (!reading && !writing) {
        setFieldEnabled(ctx, false);
        return SCAN_PAUSE_MS;
    }

    setFieldEnabled(ctx, true);
    if (!ctx->fieldEnabled) {
        updateReaderFailed(ctx, true);
        return SCAN_PAUSE_MS;
    }

    NfcTag tag;
    const error_t error = nfc_detect(ctx->reader, TECHNOLOGIES, &tag);
    if (error != ctx->lastDetectError) {
        ctx->lastDetectError = error;
        LOG_I(TAG, "Detect: %s", error_to_string(error));
    }
    updateReaderFailed(ctx, error == ERROR_TIMEOUT);
    if (error != ERROR_NONE) {
        if (error == ERROR_TIMEOUT) setFieldEnabled(ctx, false);
        // Another app that uses the reader turned the field off, so the next scan turns it on again
        if (error == ERROR_INVALID_STATE) ctx->fieldEnabled = false;
        if (++ctx->missedScans >= MAX_MISSED_SCANS) ctx->tagPresent = false;
        return SCAN_PAUSE_MS;
    }
    ctx->missedScans = 0;
    if (writing) {
        writeTag(ctx, tag);
    } else {
        readTag(ctx, tag);
    }
    return reading && isReadingSectors(ctx) ? SECTOR_PAUSE_MS : SCAN_PAUSE_MS;
}

void nfcToolStop(Context* ctx) {
    if (ctx->reader == nullptr) return;
    setFieldEnabled(ctx, false);
    device_put(ctx->reader);
    ctx->reader = nullptr;
}
