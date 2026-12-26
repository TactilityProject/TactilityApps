// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <nfc/mifare.h>
#include <nfc/ndef.h>
#include <nfc/tag.h>

#include <tactility/concurrent/task_event_group.h>

#include <lvgl.h>
#include <stdint.h>

#include <vector>

constexpr uint32_t TAB_READ = 0;
constexpr uint32_t TAB_WRITE = 1;

/** nfcToolScan() has nothing to do until something changes */
constexpr uint32_t WAIT_FOREVER = UINT32_MAX;

/** The order of the buttons on the Write tab */
enum class WriteKind : uint8_t { Text, Link, Wifi, Erase };

/** What the app task has to do after the user pressed something */
enum class Request : uint8_t { None, AskContent, AskPassword, Cancel };

/** What is shown above the choices on the Write tab */
enum class WriteResult : uint8_t {
    None,
    Written,
    Failed,
    ReadOnly,
    TooLong,
    NotSupported,
    NameTooLong,
    BadPassword,
};

/** The tag that is shown on the Read tab */
struct TagDetails {
    NfcTag tag;
    NfcTagInfo info;
    /** ERROR_NONE when there is a message */
    error_t readError;
    uint8_t message[NFC_TAG_NDEF_MAX_LENGTH];
    size_t messageLength;
};

struct Context {
    uint32_t appInstanceId = 0;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t actionBit = 0;

    // Only used by the app task
    bool fieldEnabled = false;
    /** The tag of TagDetails is still at the reader */
    bool tagPresent = false;
    uint32_t missedScans = 0;
    uint32_t readerFailures = 0;
    /** Only changes are logged */
    error_t lastDetectError = ERROR_NONE;
    TagDetails scanned {};
    uint8_t verifyBuffer[NFC_TAG_NDEF_MAX_LENGTH] {};
    /** The next sector of a MIFARE Classic tag to read */
    uint8_t nextSector = 0;
    NfcMifareSector scannedSector {};

    // Guarded by the LVGL lock
    /** Null while no reader is connected. Only the app task changes it. */
    Device* reader = nullptr;
    uint32_t tab = TAB_READ;
    Request request = Request::None;
    WriteKind writeKind = WriteKind::Text;
    bool readerFailed = false;
    bool hasDetails = false;
    TagDetails details {};
    /** The number of sectors of a MIFARE Classic tag, or 0 for other tags */
    uint8_t sectorCount = 0;
    /** The sectors that were read so far */
    std::vector<NfcMifareSector> sectors;
    NdefWifi wifi {};
    /** A message is waiting for a tag */
    bool armed = false;
    uint8_t message[NFC_TAG_NDEF_MAX_LENGTH] {};
    size_t messageLength = 0;
    WriteResult writeResult = WriteResult::None;

    // Widgets, which are null while the window isn't visible
    lv_obj_t* tabs = nullptr;
    lv_obj_t* page = nullptr;
    lv_obj_t* column = nullptr;
    lv_obj_t* statusLabel = nullptr;
};

void nfcToolCreateWidgets(lv_obj_t* parent, Context* ctx);
void nfcToolDestroyWidgets(lv_event_t* event);

/**
 * Shows the current state. Requires the LVGL lock.
 * @param[in] moveFocus whether to focus what the user is likely to press next, on devices without a touchscreen
 */
void nfcToolRender(Context* ctx, bool moveFocus);

/** Adds the last item of Context::sectors to the Read tab. Requires the LVGL lock. */
void nfcToolAppendSector(Context* ctx);

/** Shows the result of the last write without moving the focus. Requires the LVGL lock. */
void nfcToolUpdateStatus(Context* ctx);

/** Shows the dialog that the user asked for, if any. Runs on the app task. */
void nfcToolRunRequest(Context* ctx);

/** Looks for a tag, then reads or writes it. Runs on the app task. @return the time in milliseconds until the next call, or WAIT_FOREVER */
uint32_t nfcToolScan(Context* ctx);

void nfcToolStop(Context* ctx);
