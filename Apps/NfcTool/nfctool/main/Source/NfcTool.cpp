// SPDX-License-Identifier: GPL-3.0-or-later
#include "NfcTool.h"

#include <AppLocalisation.h>

#include <app/event.h>

#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/icons/shared.h>
#include <lvgl/lvgl.h>
#include <lvgl/widgets/card.h>
#include <lvgl/widgets/icon_button.h>
#include <lvgl/widgets/list.h>
#include <lvgl/widgets/tabs.h>
#include <lvgl_window_manager/dialog.h>

#include <cstdio>
#include <cstring>
#include <string>

constexpr size_t MIN_PASSWORD_LENGTH = 8;
constexpr size_t MAX_PASSWORD_LENGTH = 63;

static Context* contextOf(lv_event_t* event) {
    return static_cast<Context*>(lv_event_get_user_data(event));
}

static void wakeTask(Context* ctx) {
    task_event_group_signal(ctx->eventGroup, ctx->actionBit);
}

/* ── Widgets ──────────────────────────────────────────────────────── */

static lv_obj_t* createLabel(lv_obj_t* parent, const char* text) {
    auto* label = lv_label_create(parent);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(label, text);
    return label;
}

static lv_obj_t* createCaption(lv_obj_t* parent, const char* text) {
    auto* label = createLabel(parent, text);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), 0);
    lv_obj_set_style_text_opa(label, LV_OPA_70, 0);
    return label;
}

static lv_obj_t* createCard(lv_obj_t* parent) {
    auto* card = lvgl_card_create(parent);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, LV_DPX(4), 0);
    lv_obj_set_scrollable(card, false);
    return card;
}

/** A card that the keys can scroll to */
static lv_obj_t* createContentCard(lv_obj_t* parent) {
    auto* card = createCard(parent);
    lv_obj_set_clickable(card, true);
    lv_obj_set_click_focusable(card, true);
    return card;
}

static void createMessage(lv_obj_t* parent, const char* text) {
    createLabel(createCard(parent), text);
}

/* ── Read tab ─────────────────────────────────────────────────────── */

static std::string toHex(const uint8_t* bytes, size_t length) {
    std::string text;
    for (size_t i = 0; i < length; i++) {
        char digits[3];
        snprintf(digits, sizeof(digits), "%02X", bytes[i]);
        text += digits;
    }
    return text;
}

static const char* getTechnologyName(NfcTechnology technology) {
    switch (technology) {
        case NFC_TECHNOLOGY_ISO14443A: return "ISO 14443A";
        case NFC_TECHNOLOGY_FELICA: return "FeliCa";
        case NFC_TECHNOLOGY_ISO15693: return "ISO 15693";
    }
    return "";
}

static void createTagCard(lv_obj_t* parent, const TagDetails& details) {
    const NfcTag& tag = details.tag;
    auto* card = createContentCard(parent);
    createLabel(card, details.info.name);

    char uid[NFC_UID_MAX_LENGTH * 3 + 1] = {};
    for (size_t i = 0; i < tag.uid_length; i++) {
        snprintf(uid + i * 3, 4, i + 1 < tag.uid_length ? "%02X:" : "%02X", tag.uid[i]);
    }
    char text[96];
    snprintf(text, sizeof(text), "UID %s", uid);
    createCaption(card, text);

    if (tag.technology == NFC_TECHNOLOGY_ISO14443A) {
        snprintf(text, sizeof(text), "%s, ATQA %02X%02X, SAK %02X", getTechnologyName(tag.technology), tag.atqa[1], tag.atqa[0], tag.sak);
        createCaption(card, text);
    } else {
        createCaption(card, getTechnologyName(tag.technology));
    }
    if (details.info.capacity > 0) {
        snprintf(text, sizeof(text), tr("Capacity: %u bytes"), static_cast<unsigned>(details.info.capacity));
        createCaption(card, text);
    }
    if (details.info.supports_ndef && !details.info.writable) createCaption(card, tr("Read-only"));
}

/** @param[out] text a buffer for the text of the record */
static void createRecordCard(lv_obj_t* parent, const NdefRecord& record, char* text, size_t textSize) {
    auto* card = createContentCard(parent);
    text[0] = '\0';
    switch (record.kind) {
        case NDEF_RECORD_EMPTY:
            createLabel(card, tr("Empty"));
            return;
        case NDEF_RECORD_TEXT:
            createCaption(card, tr("Text"));
            if (ndef_get_text(&record, text, textSize) != ERROR_NONE) break;
            createLabel(card, text);
            return;
        case NDEF_RECORD_URI:
            createCaption(card, tr("Link"));
            if (ndef_get_uri(&record, text, textSize) != ERROR_NONE) break;
            createLabel(card, text);
            return;
        case NDEF_RECORD_WIFI: {
            createCaption(card, tr("Wi-Fi network"));
            NdefWifi wifi;
            if (ndef_get_wifi(&record, &wifi) != ERROR_NONE) break;
            createLabel(card, wifi.ssid);
            if (wifi.password[0] != '\0') {
                snprintf(text, textSize, tr("Password: %s"), wifi.password);
                createLabel(card, text);
            }
            return;
        }
        case NDEF_RECORD_OTHER:
            snprintf(text, textSize, "%.*s", static_cast<int>(record.type_length), reinterpret_cast<const char*>(record.type));
            createCaption(card, text);
            snprintf(text, textSize, tr("%u bytes"), static_cast<unsigned>(record.payload_length));
            createLabel(card, text);
            return;
    }
    createLabel(card, tr("This content can't be shown"));
}

static void createSectorCard(lv_obj_t* parent, unsigned number, const NfcMifareSector& sector) {
    auto* card = createContentCard(parent);
    char text[64];
    if (sector.blocks_read == 0) {
        snprintf(text, sizeof(text), tr("Sector %u"), number);
        createCaption(card, text);
        createLabel(card, tr("This sector is protected with its own keys"));
        return;
    }
    const uint8_t* key = sector.key;
    // Translators: the second value is A or B, the third one is the key as a hexadecimal number
    snprintf(text, sizeof(text), tr("Sector %u, key %s %s"), number, sector.key_type == NFC_MIFARE_KEY_A ? "A" : "B", toHex(key, NFC_MIFARE_KEY_LENGTH).c_str());
    createCaption(card, text);

    std::string content;
    for (unsigned block = 0; block < sector.block_count; block++) {
        if (block > 0) content += '\n';
        content += std::to_string(sector.first_block + block) + ": ";
        if ((sector.blocks_read & (1U << block)) == 0) {
            content += tr("Protected");
            continue;
        }
        // Narrow displays wrap the lines at the spaces
        constexpr size_t groupLength = 4;
        for (size_t i = 0; i < NFC_MIFARE_BLOCK_LENGTH; i += groupLength) {
            if (i > 0) content += ' ';
            content += toHex(&sector.data[block][i], groupLength);
        }
    }
    auto* label = createLabel(card, content.c_str());
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), 0);
}

void nfcToolAppendSector(Context* ctx) {
    if (ctx->column == nullptr || ctx->tab != TAB_READ || !ctx->hasDetails) return;
    createSectorCard(ctx->column, ctx->sectors.size() - 1, ctx->sectors.back());
}

static void renderReadTab(Context* ctx, lv_obj_t* column) {
    if (!ctx->hasDetails) {
        createMessage(column, tr("Hold a tag against the reader"));
        return;
    }
    // The arrow keys move between the cards
    lvgl_grid_navigation_add(column);

    const TagDetails& details = ctx->details;
    createTagCard(column, details);
    if (details.readError == ERROR_NOT_FOUND) {
        createMessage(column, tr("Empty"));
        return;
    }
    if (ctx->sectorCount > 0) {
        for (size_t i = 0; i < ctx->sectors.size(); i++) createSectorCard(column, i, ctx->sectors[i]);
        return;
    }
    if (details.readError == ERROR_NOT_SUPPORTED) {
        createMessage(column, tr("The content of this tag can't be read"));
        return;
    }
    if (details.readError != ERROR_NONE) {
        createMessage(column, tr("The content of this tag is damaged"));
        return;
    }

    // Too large for the stack of the LVGL task. A full URI is longer than its record.
    constexpr size_t textSize = NFC_TAG_NDEF_MAX_LENGTH + 32;
    auto* text = new char[textSize];
    size_t offset = 0;
    NdefRecord record;
    error_t error;
    while ((error = ndef_read_record(details.message, details.messageLength, &offset, &record)) == ERROR_NONE) {
        createRecordCard(column, record, text, textSize);
    }
    delete[] text;
    if (error != ERROR_NOT_FOUND) createMessage(column, tr("The content of this tag is damaged"));
}

/* ── Write tab ────────────────────────────────────────────────────── */

static const char* getWriteResultText(WriteResult result) {
    switch (result) {
        case WriteResult::None: return "";
        case WriteResult::Written: return tr("The tag was written");
        case WriteResult::Failed: return tr("Writing failed. Hold the tag still.");
        case WriteResult::ReadOnly: return tr("This tag is read-only");
        case WriteResult::TooLong: return tr("The content doesn't fit on this tag");
        case WriteResult::NotSupported: return tr("This type of tag can't be written");
        case WriteResult::NameTooLong: return tr("The network name is too long");
        case WriteResult::BadPassword: return tr("The password must have 8 to 63 characters");
    }
    return "";
}

void nfcToolUpdateStatus(Context* ctx) {
    if (ctx->statusLabel == nullptr) return;
    lv_label_set_text(ctx->statusLabel, getWriteResultText(ctx->writeResult));
    lv_obj_set_hidden(ctx->statusLabel, ctx->writeResult == WriteResult::None);
}

static void onKindPressed(lv_event_t* event) {
    auto* ctx = contextOf(event);
    ctx->writeKind = static_cast<WriteKind>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(event))));
    ctx->request = Request::AskContent;
    wakeTask(ctx);
}

static void onCancelPressed(lv_event_t* event) {
    auto* ctx = contextOf(event);
    // The button can't be deleted from its own event
    ctx->request = Request::Cancel;
    wakeTask(ctx);
}

static void renderWriteTab(Context* ctx, lv_obj_t* column, bool moveFocus) {
    if (ctx->armed) {
        auto* card = createCard(column);
        createLabel(card, ctx->writeKind == WriteKind::Erase ? tr("Hold the tag to erase against the reader") : tr("Hold the tag to write against the reader"));
        ctx->statusLabel = createLabel(card, "");
        auto* buttons = lv_obj_create(card);
        lv_obj_remove_style_all(buttons);
        lv_obj_set_size(buttons, LV_PCT(100), LV_SIZE_CONTENT);
        auto* cancel = lv_button_create(buttons);
        lv_label_set_text(lv_label_create(cancel), tr("Cancel"));
        lv_obj_add_event_cb(cancel, onCancelPressed, LV_EVENT_SHORT_CLICKED, ctx);
        lvgl_grid_navigation_add(buttons);
        if (moveFocus) lvgl_grid_navigation_focus_without_touch(buttons, cancel);
        nfcToolUpdateStatus(ctx);
        return;
    }

    if (ctx->writeResult != WriteResult::None) createMessage(column, getWriteResultText(ctx->writeResult));
    auto* list = lvgl_list_create(createCard(column));
    lv_obj_set_size(list, LV_PCT(100), LV_SIZE_CONTENT);
    const struct {
        WriteKind kind;
        const char* icon;
        const char* text;
    } choices[] = {
        { WriteKind::Text, LVGL_ICON_SHARED_EDIT_NOTE, tr("Text") },
        { WriteKind::Link, LVGL_ICON_SHARED_LINK, tr("Link") },
        { WriteKind::Wifi, LVGL_ICON_SHARED_WIFI, tr("Wi-Fi network") },
        { WriteKind::Erase, LVGL_ICON_SHARED_DELETE, tr("Erase tag") },
    };
    for (const auto& choice : choices) {
        auto* button = lvgl_list_add_button(list, choice.icon, choice.text);
        lv_obj_set_style_text_font(lv_obj_get_child(button, 0), lvgl_get_shared_icon_default_font(), 0);
        lv_obj_set_user_data(button, reinterpret_cast<void*>(static_cast<uintptr_t>(choice.kind)));
        lv_obj_add_event_cb(button, onKindPressed, LV_EVENT_SHORT_CLICKED, ctx);
    }
    lvgl_list_hide_last_divider(list);
    lvgl_grid_navigation_add(list);
    if (moveFocus) lvgl_grid_navigation_focus_without_touch(list, lv_obj_get_child(list, 0));
}

/** Waits for a tag to write the message to, or reports why there is no message */
static void arm(Context* ctx, error_t error) {
    ctx->armed = error == ERROR_NONE;
    ctx->writeResult = error == ERROR_NONE ? WriteResult::None : WriteResult::TooLong;
    nfcToolRender(ctx, true);
    wakeTask(ctx);
}

static void reject(Context* ctx, WriteResult reason) {
    ctx->writeResult = reason;
    nfcToolRender(ctx, true);
}

static void onContentEntered(bool confirmed, const char* text, void* userData) {
    if (!confirmed || text[0] == '\0') return;
    lvgl_lock();
    auto* ctx = static_cast<Context*>(userData);
    if (ctx->writeKind == WriteKind::Text) {
        arm(ctx, ndef_create_text(text, ctx->message, sizeof(ctx->message), &ctx->messageLength));
    } else if (ctx->writeKind == WriteKind::Link) {
        constexpr const char* defaultScheme = "https://";
        const bool hasScheme = strchr(text, ':') != nullptr;
        const size_t size = strlen(defaultScheme) + strlen(text) + 1;
        auto* link = new char[size];
        snprintf(link, size, "%s%s", hasScheme ? "" : defaultScheme, text);
        arm(ctx, ndef_create_uri(link, ctx->message, sizeof(ctx->message), &ctx->messageLength));
        delete[] link;
    } else if (strlen(text) >= sizeof(ctx->wifi.ssid)) {
        reject(ctx, WriteResult::NameTooLong);
    } else {
        strcpy(ctx->wifi.ssid, text);
        ctx->request = Request::AskPassword;
        wakeTask(ctx);
    }
    lvgl_unlock();
}

static void onPasswordEntered(bool confirmed, const char* text, void* userData) {
    if (!confirmed) return;
    lvgl_lock();
    auto* ctx = static_cast<Context*>(userData);
    const size_t length = strlen(text);
    if (length > MAX_PASSWORD_LENGTH || (length > 0 && length < MIN_PASSWORD_LENGTH)) {
        reject(ctx, WriteResult::BadPassword);
    } else {
        strcpy(ctx->wifi.password, text);
        arm(ctx, ndef_create_wifi(&ctx->wifi, ctx->message, sizeof(ctx->message), &ctx->messageLength));
    }
    lvgl_unlock();
}

void nfcToolRunRequest(Context* ctx) {
    lvgl_lock();
    const Request request = ctx->request;
    const WriteKind kind = ctx->writeKind;
    ctx->request = Request::None;
    if (request == Request::AskContent && kind == WriteKind::Erase) {
        arm(ctx, ndef_create_empty(ctx->message, sizeof(ctx->message), &ctx->messageLength));
    } else if (request == Request::Cancel && ctx->armed) {
        ctx->armed = false;
        ctx->writeResult = WriteResult::None;
        nfcToolRender(ctx, true);
    }
    lvgl_unlock();

    if (request == Request::AskPassword) {
        window_manager_input_dialog(ctx->appInstanceId, tr("Wi-Fi network"), tr("Password, or nothing for an open network"), nullptr, tr("OK"), tr("Cancel"), onPasswordEntered, ctx);
    } else if (request == Request::AskContent && kind != WriteKind::Erase) {
        const char* title = kind == WriteKind::Text ? tr("Text") : kind == WriteKind::Link ? tr("Link") : tr("Wi-Fi network");
        const char* message = kind == WriteKind::Text ? tr("Text to write") : kind == WriteKind::Link ? tr("Address to open") : tr("Network name");
        window_manager_input_dialog(ctx->appInstanceId, title, message, nullptr, tr("OK"), tr("Cancel"), onContentEntered, ctx);
    }
}

/* ── Window ───────────────────────────────────────────────────────── */

void nfcToolRender(Context* ctx, bool moveFocus) {
    if (ctx->page == nullptr) return;
    ctx->statusLabel = nullptr;
    lv_obj_clean(ctx->page);
    lv_obj_scroll_to_y(ctx->page, 0, LV_ANIM_OFF);

    // The padding is around the cards, so there is room for the outline of the focused one
    auto* column = lv_obj_create(ctx->page);
    ctx->column = column;
    lv_obj_remove_style_all(column);
    lv_obj_set_size(column, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(column, LV_DPX(6), 0);
    lv_obj_set_style_pad_row(column, LV_DPX(6), 0);
    if (ctx->reader == nullptr) {
        createMessage(column, tr("No NFC reader found"));
    } else if (ctx->readerFailed) {
        createMessage(column, tr("The NFC reader doesn't respond"));
    } else if (ctx->tab == TAB_READ) {
        renderReadTab(ctx, column);
    } else {
        renderWriteTab(ctx, column, moveFocus);
    }
}

static void onTabChanged(lv_event_t* event) {
    auto* ctx = contextOf(event);
    ctx->tab = lvgl_tabs_get_selected(ctx->tabs);
    ctx->hasDetails = false;
    ctx->request = Request::None;
    ctx->armed = false;
    ctx->writeResult = WriteResult::None;
    nfcToolRender(ctx, false);
    wakeTask(ctx);
}

static void onClosePressed(lv_event_t* event) {
    app_event_emit_close(contextOf(event)->appInstanceId);
}

static void createHeader(lv_obj_t* parent, Context* ctx) {
    auto* header = lv_obj_create(parent);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(header, LV_DPX(4), 0);
    lv_obj_set_style_pad_column(header, LV_DPX(4), 0);

    auto* closeGroup = lv_obj_create(header);
    lv_obj_remove_style_all(closeGroup);
    lv_obj_set_size(closeGroup, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    auto* close = lvgl_icon_button_create(closeGroup);
    lv_obj_add_event_cb(close, onClosePressed, LV_EVENT_SHORT_CLICKED, ctx);
    auto* label = lv_label_create(close);
    lv_label_set_text(label, LV_SYMBOL_CLOSE);
    lv_obj_center(label);
    lvgl_grid_navigation_add(closeGroup);

    ctx->tabs = lvgl_tabs_create(header);
    lvgl_tabs_set_mode(ctx->tabs, LVGL_TABS_MODE_WRAP);
    lvgl_tabs_add_tab(ctx->tabs, tr("Read"));
    lvgl_tabs_add_tab(ctx->tabs, tr("Write"));
    lvgl_tabs_set_selected(ctx->tabs, ctx->tab);
    lv_obj_add_event_cb(ctx->tabs, onTabChanged, LV_EVENT_VALUE_CHANGED, ctx);
    lvgl_grid_navigation_focus_without_touch(closeGroup, close);
}

void nfcToolCreateWidgets(lv_obj_t* parent, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    lv_obj_set_scrollable(parent, false);
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(parent, LV_DPX(2), 0);
    createHeader(parent, ctx);

    ctx->page = lv_obj_create(parent);
    lv_obj_remove_style_all(ctx->page);
    lv_obj_set_width(ctx->page, LV_PCT(100));
    lv_obj_set_flex_grow(ctx->page, 1);
    nfcToolRender(ctx, false);
    // Scanning only runs while the window is visible
    wakeTask(ctx);
}

void nfcToolDestroyWidgets(void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    ctx->tabs = nullptr;
    ctx->page = nullptr;
    ctx->column = nullptr;
    ctx->statusLabel = nullptr;
}
