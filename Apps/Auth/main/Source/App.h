// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/concurrent/task_event_group.h>
#include <tactility/freertos/semphr.h>

#include <app/instance.h>
#include <lvgl/lvgl.h>
#include <lvgl_window_manager/window_manager.h>

#include "Vault.h"

namespace auth {

constexpr const char* APP_ID = "julieff.auth";

enum class Page { Pin, Codes, Account, Add, Type, Web, Scan };
/** Work that a widget asks the app task to do. */
enum class Request { None, SubmitPin, SaveTyped, Delete, StartHotspot };

/** Accounts on their way to the vault, from the web server's task or from the camera. */
struct Inbox {
    SemaphoreHandle_t mutex = nullptr;
    TaskEventGroup* events = nullptr;
    uint32_t bit = 0;
    Account items[ACCOUNT_MAX];
    size_t count = 0;
    /** Accounts taken so far, including repeats of a queued one */
    size_t accepted = 0;
    int skipped = 0;
    /** Accounts that didn't fit into the inbox */
    size_t dropped = 0;
};

/** What the Web page shows. */
struct WebState {
    char url[96] = {};
    char network[256] = {};
    char joinCode[96] = {};
    char received[256] = {};
    bool canStartHotspot = false;
};

/**
 * State shared by the app task and the LVGL thread. It's guarded by the LVGL lock.
 * Only the app task changes the vault.
 */
struct App {
    AppInstanceId instance = 0;
    TaskEventGroup events = {};
    uint32_t wakeBit = 0;
    WindowId window = 0;
    Vault vault;
    Inbox inbox;
    WebState web;

    Page page = Page::Pin;
    Request request = Request::None;
    bool visible = false;
    bool creating = false;
    bool broken = false;
    bool busy = false;
    bool hasCamera = false;
    bool confirmDelete = false;
    size_t selected = 0;
    /** The account whose deletion was confirmed */
    size_t deleting = 0;
    char status[256] = {};
    char pin[PIN_MAX + 1] = {};
    char pinRepeat[PIN_MAX + 1] = {};
    char name[NAME_SIZE] = {};
    char secret[2 * SECRET_MAX + 8] = {};

    // Widgets of the shown page
    lv_obj_t* root = nullptr;
    lv_obj_t* codeLabels[ACCOUNT_MAX] = {};
    lv_obj_t* codeBars[ACCOUNT_MAX] = {};
    lv_obj_t* clockWarning = nullptr;
    lv_obj_t* preview = nullptr;
    lv_timer_t* refreshTimer = nullptr;
    /** The page must be built again */
    bool rebuild = false;
};

}
