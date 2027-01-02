// SPDX-License-Identifier: GPL-3.0-or-later
#include "Ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <initializer_list>

#include <tactility/system_time.h>

#include <app/event.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/theme.h>
#include <lvgl/widgets/card.h>
#include <lvgl/widgets/list.h>
#include <lvgl/widgets/qr.h>
#include <lvgl/widgets/toolbar.h>
#include <AppLocalisation.h>
#include <lvgl_window_manager/window_manager.h>
#include <monocypher.h>

#include "Totp.h"

namespace auth {

namespace {

constexpr uint32_t REFRESH_MS = 1000;
constexpr uint32_t MONO_STEP_SECONDS = 5;
// 2025-01-01. An earlier time means the clock was never set.
constexpr uint64_t EARLIEST_TIME = 1735689600;

/**
 * Enter submits a field when it's pressed, and the page changes before it's released.
 * The release must not click what has the focus by then.
 */
void ignoreHeldKey() {
    lv_indev_t* input = lv_indev_active();
    if (input != nullptr) lv_indev_wait_release(input);
}

App* appOf(lv_event_t* event) {
    return static_cast<App*>(lv_event_get_user_data(event));
}

void ask(App* app, Request request) {
    ignoreHeldKey();
    if (app->busy || app->request != Request::None) return;
    app->request = request;
    task_event_group_signal(&app->events, app->wakeBit);
}

/** Switches the page from a widget callback or the app task. */
void open(App* app, Page page) {
    app->status[0] = '\0';
    app->confirmDelete = false;
    showPage(app, page);
}

void onClose(lv_event_t* event) {
    app_event_emit_close(appOf(event)->instance);
}

void onBackToCodes(lv_event_t* event) {
    open(appOf(event), Page::Codes);
}

void onBackToAdd(lv_event_t* event) {
    open(appOf(event), Page::Add);
}

void onAdd(lv_event_t* event) {
    open(appOf(event), Page::Add);
}

void onType(lv_event_t* event) {
    App* app = appOf(event);
    app->name[0] = '\0';
    crypto_wipe(app->secret, sizeof(app->secret));
    open(app, Page::Type);
}

void onScan(lv_event_t* event) {
    open(appOf(event), Page::Scan);
}

void onWeb(lv_event_t* event) {
    App* app = appOf(event);
    app->web = WebState();
    open(app, Page::Web);
}

void onHotspot(lv_event_t* event) {
    ask(appOf(event), Request::StartHotspot);
}

void onAccount(lv_event_t* event) {
    App* app = appOf(event);
    const auto index = static_cast<size_t>(lv_obj_get_index(lv_event_get_target_obj(event)));
    if (index >= app->vault.count()) return;
    app->selected = index;
    open(app, Page::Account);
}

void onDelete(lv_event_t* event) {
    App* app = appOf(event);
    app->confirmDelete = true;
    showPage(app, Page::Account);
}

void onDeleteConfirmed(lv_event_t* event) {
    App* app = appOf(event);
    // The selection can change before the app task gets to the request
    if (!app->busy && app->request == Request::None) app->deleting = app->selected;
    ask(app, Request::Delete);
}

void onDeleteCancelled(lv_event_t* event) {
    App* app = appOf(event);
    app->confirmDelete = false;
    showPage(app, Page::Account);
}

/** Copies the field into the buffer that the user data of the field names. */
void onFieldChanged(lv_event_t* event) {
    lv_obj_t* field = lv_event_get_target_obj(event);
    auto* buffer = static_cast<char*>(lv_obj_get_user_data(field));
    snprintf(buffer, lv_textarea_get_max_length(field) + 1, "%s", lv_textarea_get_text(field));
}

void onSubmitPin(lv_event_t* event) {
    ask(appOf(event), Request::SubmitPin);
}

void onSaveTyped(lv_event_t* event) {
    ask(appOf(event), Request::SaveTyped);
}

lv_obj_t* createToolbar(lv_obj_t* parent, const char* title, const char* icon, lv_event_cb_t callback, App* app) {
    lv_obj_t* toolbar = window_manager_toolbar_create(parent, app->instance, title);
    lv_obj_set_width(toolbar, LV_PCT(100));
    lvgl_toolbar_set_nav_action(toolbar, icon, callback, app);
    return toolbar;
}

lv_obj_t* createContent(lv_obj_t* parent) {
    lv_obj_t* content = lv_obj_create(parent);
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_height(content, 0);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_radius(content, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(content, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(content, LV_DPX(8), LV_STATE_DEFAULT);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);
    return content;
}

lv_obj_t* createLabel(lv_obj_t* parent, const char* text) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t* createCard(lv_obj_t* parent) {
    lv_obj_t* card = lvgl_card_create(parent);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(card, LV_DPX(8), LV_STATE_DEFAULT);
    lv_obj_set_scrollable(card, false);
    return card;
}

lv_obj_t* createField(lv_obj_t* parent, const char* placeholder, char* buffer, size_t size, App* app, lv_event_cb_t onEnter) {
    lv_obj_t* field = lv_textarea_create(parent);
    lv_obj_set_width(field, LV_PCT(100));
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_max_length(field, size - 1);
    lv_textarea_set_placeholder_text(field, placeholder);
    lv_textarea_set_text(field, buffer);
    lv_obj_set_user_data(field, buffer);
    lv_obj_add_event_cb(field, onFieldChanged, LV_EVENT_VALUE_CHANGED, app);
    lv_obj_add_event_cb(field, onEnter, LV_EVENT_READY, app);
    return field;
}

lv_obj_t* createButton(lv_obj_t* parent, const char* text, lv_event_cb_t callback, App* app) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_width(button, LV_PCT(100));
    lv_label_set_text(lv_label_create(button), text);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, app);
    return button;
}

void createPinPage(lv_obj_t* parent, App* app) {
    createToolbar(parent, app->creating ? tr("Create PIN") : tr("Auth"), LV_SYMBOL_CLOSE, onClose, app);
    lv_obj_t* content = createContent(parent);
    if (app->broken) {
        createLabel(content, app->status);
        return;
    }
    if (app->creating) {
        lv_label_set_text_fmt(createLabel(content, ""), LV_SYMBOL_WARNING " %s",
                              tr("There is no backup or export. If you forget the PIN, or lose or erase this device, your accounts are gone. Keep the recovery codes of your sites."));
    }
    lv_obj_t* field = createField(content, app->creating ? tr("New PIN") : tr("PIN"), app->pin, sizeof(app->pin), app, onSubmitPin);
    lv_textarea_set_password_mode(field, true);
    if (app->creating) {
        lv_obj_t* repeat = createField(content, tr("Repeat the PIN"), app->pinRepeat, sizeof(app->pinRepeat), app, onSubmitPin);
        lv_textarea_set_password_mode(repeat, true);
    }
    createButton(content, app->creating ? tr("Create") : tr("Unlock"), onSubmitPin, app);
    createLabel(content, app->status);
    lv_group_focus_obj(field);
}

/** "123456" becomes "123 456" */
void formatCode(const char* code, char* out, size_t size) {
    const int half = static_cast<int>(strlen(code) / 2);
    snprintf(out, size, "%.*s %s", half, code, code + half);
}

void refreshCodes(lv_timer_t* timer) {
    auto* app = static_cast<App*>(lv_timer_get_user_data(timer));
    const bool synced = system_time_is_synced();
    const auto now = static_cast<uint64_t>(time(nullptr));
    // A clock that kept running can be right without having been synced since the device started
    const bool usable = synced || now >= EARLIEST_TIME;
    lv_obj_set_hidden(app->clockWarning, synced);
    for (size_t i = 0; i < app->vault.count(); i++) {
        if (app->codeLabels[i] == nullptr) continue;
        const Account& account = app->vault.at(i);
        char code[CODE_SIZE];
        char spaced[CODE_SIZE + 1];
        if (!usable || !totpCode(account, now, code)) {
            lv_label_set_text(app->codeLabels[i], "--- ---");
            continue;
        }
        formatCode(code, spaced, sizeof(spaced));
        uint32_t left = account.period - static_cast<uint32_t>(now % account.period);
        // Displays without colours often refresh slowly
        if (lvgl_theme_is_mono()) left = (left + MONO_STEP_SECONDS - 1) / MONO_STEP_SECONDS * MONO_STEP_SECONDS;
        char text[32];
        snprintf(text, sizeof(text), "%s   %lus", spaced, static_cast<unsigned long>(left));
        // Setting the same text would redraw it anyway
        if (strcmp(lv_label_get_text(app->codeLabels[i]), text) != 0) lv_label_set_text(app->codeLabels[i], text);
        if (app->codeBars[i] != nullptr) {
            lv_bar_set_value(app->codeBars[i], static_cast<int32_t>(left), LV_ANIM_OFF);
        }
    }
}

void createCodesPage(lv_obj_t* parent, App* app) {
    lv_obj_t* toolbar = createToolbar(parent, tr("Auth"), LV_SYMBOL_CLOSE, onClose, app);
    lvgl_toolbar_add_text_button_action(toolbar, LV_SYMBOL_PLUS, onAdd, app);
    lv_obj_t* content = createContent(parent);

    app->clockWarning = createCard(content);
    createLabel(app->clockWarning, tr("Clock not synced. If a code is rejected, connect to Wi-Fi to sync the time."));
    if (app->status[0] != '\0') createLabel(content, app->status);

    if (app->vault.count() == 0) {
        createLabel(content, tr("No accounts yet."));
        createButton(content, tr("Add account"), onAdd, app);
    } else {
        lv_obj_t* list = lvgl_list_create(content);
        lv_obj_set_size(list, LV_PCT(100), LV_SIZE_CONTENT);
        for (size_t i = 0; i < app->vault.count(); i++) {
            // Its own label would be laid out for a single line
            lv_obj_t* button = lvgl_list_add_button(list, nullptr, nullptr);
            lv_obj_set_flex_flow(button, LV_FLEX_FLOW_COLUMN);
            createLabel(button, app->vault.at(i).name);
            app->codeLabels[i] = createLabel(button, "");
            if (!lvgl_theme_is_mono()) {
                lv_obj_t* bar = lv_bar_create(button);
                lv_obj_set_size(bar, LV_PCT(100), LV_DPX(4));
                lv_bar_set_range(bar, 0, static_cast<int32_t>(app->vault.at(i).period));
                app->codeBars[i] = bar;
            }
            lv_obj_add_event_cb(button, onAccount, LV_EVENT_CLICKED, app);
        }
        lvgl_list_hide_last_divider(list);
    }

    app->refreshTimer = lv_timer_create(refreshCodes, REFRESH_MS, app);
    refreshCodes(app->refreshTimer);
}

void createAccountPage(lv_obj_t* parent, App* app) {
    createToolbar(parent, tr("Account"), LV_SYMBOL_LEFT, onBackToCodes, app);
    lv_obj_t* content = createContent(parent);
    if (app->selected >= app->vault.count()) return;
    const Account& account = app->vault.at(app->selected);
    createLabel(content, account.name);
    static const char* const ALGORITHMS[] = { "SHA1", "SHA256", "SHA512" };
    char details[96];
    snprintf(details, sizeof(details), tr("%s, %u digits, %lu s"), ALGORITHMS[static_cast<int>(account.algorithm)],
             account.digits, static_cast<unsigned long>(account.period));
    createLabel(content, details);

    if (!app->confirmDelete) {
        createButton(content, tr("Delete"), onDelete, app);
        return;
    }
    lv_obj_t* card = createCard(content);
    createLabel(card, tr("Delete this account? Turn off 2FA on the site first, or you may be locked out."));
    lv_obj_t* row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, LV_DPX(8), LV_STATE_DEFAULT);
    lv_obj_t* cancel = createButton(row, tr("Cancel"), onDeleteCancelled, app);
    lv_obj_set_width(cancel, LV_SIZE_CONTENT);
    lv_obj_t* confirm = createButton(row, tr("Delete"), onDeleteConfirmed, app);
    lv_obj_set_width(confirm, LV_SIZE_CONTENT);
    lvgl_grid_navigation_add(row);
}

void createAddPage(lv_obj_t* parent, App* app) {
    createToolbar(parent, tr("Add account"), LV_SYMBOL_LEFT, onBackToCodes, app);
    lv_obj_t* content = createContent(parent);
    createButton(content, tr("Type it in"), onType, app);
    if (app->hasCamera) createButton(content, tr("Scan QR code"), onScan, app);
    createButton(content, tr("From phone or computer"), onWeb, app);
}

void createTypePage(lv_obj_t* parent, App* app) {
    createToolbar(parent, tr("Type it in"), LV_SYMBOL_LEFT, onBackToAdd, app);
    lv_obj_t* content = createContent(parent);
    lv_obj_t* name = createField(content, tr("Name, e.g. GitHub"), app->name, sizeof(app->name), app, onSaveTyped);
    createField(content, tr("Secret key"), app->secret, sizeof(app->secret), app, onSaveTyped);
    createButton(content, tr("Save"), onSaveTyped, app);
    createLabel(content, app->status);
    lv_group_focus_obj(name);
}

/** A card that the keys can scroll to. */
lv_obj_t* createCodeCard(lv_obj_t* parent, const char* text, const char* data) {
    lv_obj_t* card = createCard(parent);
    createLabel(card, text);
    lv_obj_t* code = lvgl_qr_create(card);
    lv_obj_set_size(code, LV_PCT(100), LV_DPX(160));
    lvgl_qr_set_data(code, data);
    lv_obj_set_clickable(card, true);
    lv_obj_set_click_focusable(card, true);
    return card;
}

void createWebPage(lv_obj_t* parent, App* app) {
    createToolbar(parent, tr("From phone or computer"), LV_SYMBOL_LEFT, onBackToAdd, app);
    lv_obj_t* content = createContent(parent);
    for (const char* text : { app->web.network, app->status, app->web.received }) {
        if (text[0] != '\0') createLabel(content, text);
    }
    lv_obj_t* cards = lv_obj_create(content);
    lv_obj_remove_style_all(cards);
    lv_obj_set_size(cards, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cards, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cards, LV_DPX(8), LV_STATE_DEFAULT);
    if (app->web.joinCode[0] != '\0') createCodeCard(cards, tr("1. Join the hotspot"), app->web.joinCode);
    if (app->web.url[0] != '\0') createCodeCard(cards, app->web.url, app->web.url);
    if (app->web.canStartHotspot) createButton(cards, tr("Start hotspot"), onHotspot, app);
    lvgl_grid_navigation_add(cards);
}

void createScanPage(lv_obj_t* parent, App* app) {
    createToolbar(parent, tr("Scan QR code"), LV_SYMBOL_LEFT, onBackToAdd, app);
    lv_obj_t* content = createContent(parent);
    createLabel(content, app->status[0] != '\0' ? app->status : tr("Point the camera at the QR code."));
    app->preview = lv_canvas_create(content);
    lv_obj_set_width(app->preview, LV_PCT(100));
    lv_obj_set_flex_grow(app->preview, 1);
}

void clearWidgets(App* app) {
    if (app->refreshTimer != nullptr) {
        lv_timer_delete(app->refreshTimer);
        app->refreshTimer = nullptr;
    }
    memset(app->codeLabels, 0, sizeof(app->codeLabels));
    memset(app->codeBars, 0, sizeof(app->codeBars));
    app->clockWarning = nullptr;
    app->preview = nullptr;
}

void build(App* app) {
    app->rebuild = false;
    clearWidgets(app);
    lv_obj_t* parent = app->root;
    lv_obj_clean(parent);
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(parent, false);
    lv_obj_set_style_pad_row(parent, 0, LV_STATE_DEFAULT);
    switch (app->page) {
        case Page::Pin: createPinPage(parent, app); break;
        case Page::Codes: createCodesPage(parent, app); break;
        case Page::Account: createAccountPage(parent, app); break;
        case Page::Add: createAddPage(parent, app); break;
        case Page::Type: createTypePage(parent, app); break;
        case Page::Web: createWebPage(parent, app); break;
        case Page::Scan: createScanPage(parent, app); break;
    }
}

void onRootDeleted(lv_event_t* event) {
    auto* app = static_cast<App*>(lv_event_get_user_data(event));
    clearWidgets(app);
    app->root = nullptr;
    app->visible = false;
}

}

void showPage(App* app, Page page) {
    app->page = page;
    ignoreHeldKey();
    app->rebuild = true;
    task_event_group_signal(&app->events, app->wakeBit);
}

void updateWindow(App* app) {
    WindowContent content {};
    if (!window_manager_begin(app->window, &content)) return;
    if (content.is_new) {
        app->root = content.root;
        app->visible = true;
        lv_obj_add_event_cb(content.root, onRootDeleted, LV_EVENT_DELETE, app);
    }
    if (content.is_new || app->rebuild) build(app);
    window_manager_end(app->window);
}

}
