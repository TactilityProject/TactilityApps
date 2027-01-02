// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <tactility/check.h>
#include <tactility/freertos/task.h>

#include <AppLocalisation.h>
#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>
#include <lvgl_window_manager/window_manager.h>
#include <monocypher.h>

#include "App.h"
#include "Inbox.h"
#include "Memory.h"
#include "QrScan.h"
#include "Storage.h"
#include "Ui.h"
#include "WebAdd.h"

using namespace auth;

namespace {

constexpr uint32_t ARGON2_BLOCKS = 1024;
constexpr size_t PATH_SIZE = 256;

/** Holds the LVGL lock for a scope. */
struct LvglLock {
    LvglLock() { lvgl_lock(); }
    ~LvglLock() { lvgl_unlock(); }
};

/** What the app task keeps to itself. */
struct Task {
    App& app;
    WebAdd web;
    QrScan scan;
    char vaultPath[PATH_SIZE] = {};
    bool scanFailed = false;

    explicit Task(App& app) : app(app), web(&app.inbox) {}
};

bool makePaths(Task& task) {
    char directory[PATH_SIZE];
    if (app_paths_get_user_data_directory(APP_ID, directory, sizeof(directory)) != ERROR_NONE) return false;
    for (char* p = directory + 1; *p != '\0'; p++) {
        if (*p != '/') continue;
        *p = '\0';
        mkdir(directory, 0755);
        *p = '/';
    }
    mkdir(directory, 0755);
    const int vault = snprintf(task.vaultPath, PATH_SIZE, "%s/vault", directory);
    return vault > 0 && vault < static_cast<int>(PATH_SIZE);
}

void setStatus(App& app, const char* status) {
    snprintf(app.status, sizeof(app.status), "%s", status);
}

/** Looks for an existing vault. A vault that can't be read must never be replaced by a new one. */
void findVault(Task& task) {
    App& app = task.app;
    SecureBytes file(VAULT_FILE_MAX);
    size_t size = 0;
    const ReadResult result = makePaths(task) && file.data() != nullptr
        ? readFile(task.vaultPath, file.data(), file.size(), size) : ReadResult::Failed;
    app.creating = result == ReadResult::Missing;
    app.broken = result == ReadResult::Failed;
    if (app.broken) setStatus(app, tr("The stored accounts can't be read."));
}

bool save(Task& task) {
    SecureBytes file(VAULT_FILE_MAX);
    size_t size = 0;
    return file.data() != nullptr && task.app.vault.seal(file.data(), size) && writeFile(task.vaultPath, file.data(), size);
}

VaultResult openVault(Task& task, const char* pin) {
    SecureBytes file(VAULT_FILE_MAX);
    size_t size = 0;
    if (file.data() == nullptr) return VaultResult::NoMemory;
    if (readFile(task.vaultPath, file.data(), file.size(), size) != ReadResult::Ok) return VaultResult::Damaged;
    return task.app.vault.open(pin, file.data(), size);
}

void submitPin(Task& task) {
    App& app = task.app;
    char pin[PIN_MAX + 1];
    bool creating;
    {
        LvglLock lock;
        creating = app.creating;
        if (app.broken) return;
        if (creating && strlen(app.pin) < PIN_MIN) {
            setStatus(app, tr("Use at least 4 characters."));
        } else if (creating && strcmp(app.pin, app.pinRepeat) != 0) {
            setStatus(app, tr("The PINs don't match."));
        } else if (!creating && app.pin[0] == '\0') {
            setStatus(app, tr("Enter your PIN."));
        } else {
            setStatus(app, creating ? tr("Creating...") : tr("Unlocking..."));
            app.busy = true;
        }
        memcpy(pin, app.pin, sizeof(pin));
        if (!app.busy) crypto_wipe(pin, sizeof(pin));
        showPage(&app, Page::Pin);
        if (!app.busy) return;
    }
    // Deriving the key takes a while
    updateWindow(&app);

    VaultResult result = creating ? app.vault.create(pin, ARGON2_BLOCKS) : openVault(task, pin);
    crypto_wipe(pin, sizeof(pin));
    const bool stored = !creating || result != VaultResult::Ok || save(task);

    LvglLock lock;
    app.busy = false;
    crypto_wipe(app.pin, sizeof(app.pin));
    crypto_wipe(app.pinRepeat, sizeof(app.pinRepeat));
    Page page = Page::Pin;
    if (result == VaultResult::Ok && stored) {
        app.creating = false;
        app.status[0] = '\0';
        page = Page::Codes;
    } else if (result == VaultResult::Ok) {
        app.vault.lock();
        setStatus(app, tr("Could not save. Check the free space."));
    } else if (result == VaultResult::WrongPin) {
        setStatus(app, tr("Wrong PIN."));
    } else if (result == VaultResult::NoMemory) {
        setStatus(app, tr("Not enough memory. Close other apps."));
    } else {
        app.broken = true;
        setStatus(app, tr("The stored accounts can't be read. They may be from another device."));
    }
    showPage(&app, page);
}

void appendName(char* list, size_t size, const char* name) {
    const size_t length = strlen(list);
    if (length + 1 < size) snprintf(list + length, size - length, "%s%s", length == 0 ? tr("Added: ") : ", ", name);
}

/** Moves the accounts of the inbox into the vault. */
void takeAccounts(Task& task) {
    App& app = task.app;
    size_t added = 0;
    size_t duplicates = 0;
    size_t full = 0;
    size_t before = 0;
    size_t dropped = 0;
    int skipped = 0;
    xSemaphoreTake(app.inbox.mutex, portMAX_DELAY);
    {
        LvglLock lock;
        if (!app.vault.isUnlocked()) {
            xSemaphoreGive(app.inbox.mutex);
            return;
        }
        before = app.vault.count();
        for (size_t i = 0; i < app.inbox.count; i++) {
            switch (app.vault.add(app.inbox.items[i])) {
                case AddResult::Added: added++; break;
                case AddResult::Duplicate: duplicates++; break;
                case AddResult::Full: full++; break;
            }
        }
        skipped = app.inbox.skipped;
        dropped = app.inbox.dropped;
    }
    crypto_wipe(app.inbox.items, app.inbox.count * sizeof(Account));
    app.inbox.count = 0;
    app.inbox.skipped = 0;
    app.inbox.dropped = 0;
    xSemaphoreGive(app.inbox.mutex);
    if (added + duplicates + full + dropped == 0 && skipped == 0) return;

    const bool saved = added == 0 || save(task);

    LvglLock lock;
    // An account that isn't stored must not look added, or the user relies on it
    while (!saved && app.vault.count() > before) app.vault.remove(app.vault.count() - 1);
    for (size_t i = before; i < app.vault.count(); i++) {
        appendName(app.web.received, sizeof(app.web.received), app.vault.at(i).name);
    }
    char status[sizeof(app.status)];
    if (!saved) snprintf(status, sizeof(status), "%s", tr("Could not save. Check the free space."));
    // The inbox holds as many accounts as the list, so what overflowed it has no room there either
    else if (full + dropped > 0) snprintf(status, sizeof(status), tr("The list is full. %u not added."), static_cast<unsigned>(full + dropped));
    else if (skipped > 0) snprintf(status, sizeof(status), tr("Added %u. Skipped %d that aren't time-based."), static_cast<unsigned>(added), skipped);
    else if (added == 0) snprintf(status, sizeof(status), "%s", tr("Already in the list."));
    else snprintf(status, sizeof(status), tr("Added %u."), static_cast<unsigned>(added));

    Page page = app.page;
    // A typed secret stays for another try. The camera would deliver the same code again at once.
    if ((page == Page::Type && saved) || page == Page::Scan) {
        crypto_wipe(app.secret, sizeof(app.secret));
        page = Page::Codes;
    }
    setStatus(app, status);
    showPage(&app, page);
}

void saveTyped(Task& task) {
    App& app = task.app;
    char name[NAME_SIZE];
    char secret[sizeof(app.secret)];
    {
        LvglLock lock;
        memcpy(name, app.name, sizeof(name));
        memcpy(secret, app.secret, sizeof(secret));
    }
    // A typed link brings its own name
    const bool named = name[0] != '\0' || strncmp(secret, "otpauth", 7) == 0;
    size_t dropped = 0;
    const int added = named ? deliver(app.inbox, name, secret, &dropped) : -1;
    crypto_wipe(secret, sizeof(secret));
    if (added > 0 || dropped > 0) return;

    LvglLock lock;
    setStatus(app, !named ? tr("Enter a name.") : tr("That isn't a valid secret key."));
    showPage(&app, Page::Type);
}

/** Removes the confirmed account. Call it with app.busy set, which refuses further requests. */
void deleteConfirmed(Task& task) {
    App& app = task.app;
    Account removed;
    size_t index = 0;
    bool found = false;
    {
        LvglLock lock;
        index = app.deleting;
        found = index < app.vault.count();
        if (found) {
            removed = app.vault.at(index);
            app.vault.remove(index);
        }
        app.confirmDelete = false;
        app.status[0] = '\0';
        // The account page would now show another account
        showPage(&app, Page::Codes);
    }
    const bool saved = !found || save(task);

    LvglLock lock;
    app.busy = false;
    if (!saved) {
        app.vault.insert(index, removed);
        setStatus(app, tr("Could not delete. Check the free space."));
        showPage(&app, Page::Codes);
    }
    crypto_wipe(&removed, sizeof(removed));
}

void publishWeb(App& app, const WebState& state) {
    {
        LvglLock lock;
        char received[sizeof(app.web.received)];
        memcpy(received, app.web.received, sizeof(received));
        app.web = state;
        memcpy(app.web.received, received, sizeof(received));
        if (app.page == Page::Web) showPage(&app, Page::Web);
    }
    // Starting the hotspot takes a while
    updateWindow(&app);
}

/** Runs the web server and the camera only while their page is on screen. */
void syncServices(Task& task) {
    App& app = task.app;
    bool wantWeb;
    bool wantScan;
    {
        LvglLock lock;
        wantWeb = app.visible && app.page == Page::Web;
        wantScan = app.visible && app.page == Page::Scan;
    }

    if (wantWeb && !task.web.isRunning()) {
        WebState state;
        task.web.start(state);
        publishWeb(app, state);
    } else if (!wantWeb && task.web.isRunning()) {
        task.web.stop();
    }

    if (!wantScan) {
        task.scanFailed = false;
        if (task.scan.isRunning()) task.scan.stop(app);
    } else if (!task.scan.isRunning() && !task.scanFailed && !task.scan.start()) {
        task.scanFailed = true;
        LvglLock lock;
        if (app.visible && app.page == Page::Scan) {
            setStatus(app, tr("Could not open the camera."));
            showPage(&app, Page::Scan);
        }
    }
}

void handleRequest(Task& task) {
    App& app = task.app;
    Request request;
    {
        LvglLock lock;
        request = app.request;
        app.request = Request::None;
        if (request == Request::Delete) app.busy = true;
    }
    switch (request) {
        case Request::None: break;
        case Request::SubmitPin: submitPin(task); break;
        case Request::SaveTyped: saveTyped(task); break;
        case Request::Delete: deleteConfirmed(task); break;
        case Request::StartHotspot: {
            // The user may have left the page, which stops the server
            if (!task.web.isRunning()) break;
            WebState state;
            snprintf(state.network, sizeof(state.network), "%s", tr("Starting the hotspot..."));
            publishWeb(app, state);
            task.web.startHotspot(state);
            publishWeb(app, state);
            break;
        }
    }
}

void run(App& app, AppEventSubscription& subscription) {
    void* memory = allocate(sizeof(Task));
    check(memory != nullptr);
    Task* task = new (memory) Task(app);
    findVault(*task);
    app.hasCamera = QrScan::hasCamera();

    // Without a window the app has no way to close, so it ends
    bool shouldClose = window_manager_open(app.instance, &app.events, &app.window, nullptr) != ERROR_NONE;
    while (!shouldClose) {
        const bool scanning = task->scan.isRunning();
        task_event_group_wait_any(&app.events, nullptr, scanning ? pdMS_TO_TICKS(20) : portMAX_DELAY);
        updateWindow(&app);
        AppEvent event {};
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) shouldClose = true;
        }
        if (shouldClose) break;
        handleRequest(*task);
        syncServices(*task);
        if (task->scan.isRunning()) task->scan.poll(app);
        takeAccounts(*task);
    }

    // The sender of an account that is still queued was already told that it arrived
    task->web.stop();
    takeAccounts(*task);
    window_manager_close(app.window);
    task->scan.stop(app);
    task->~Task();
    release(memory);
}

}

extern "C" int main(int, char*[]) {
    AppL10nScope l10n(APP_ID);
    // On the heap: the inbox alone is larger than the stack of the app task
    void* memory = allocate(sizeof(App));
    check(memory != nullptr);
    App* app = new (memory) App();
    app->instance = app_scheduler_current_app_id();

    task_event_group_construct(&app->events);
    check(task_event_group_claim_bit(&app->events, &app->wakeBit) == ERROR_NONE);
    app->inbox.events = &app->events;
    app->inbox.bit = app->wakeBit;
    app->inbox.mutex = xSemaphoreCreateMutex();
    check(app->inbox.mutex != nullptr);
    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &app->events) == ERROR_NONE);

    run(*app, subscription);

    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_release_bit(&app->events, app->wakeBit);
    task_event_group_destruct(&app->events);
    vSemaphoreDelete(app->inbox.mutex);
    crypto_wipe(app->pin, sizeof(app->pin));
    crypto_wipe(app->secret, sizeof(app->secret));
    app->~App();
    release(memory);
    return 0;
}
