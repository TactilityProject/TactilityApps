// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowDialog.h"

#include "../platform/Platform.h"

#include <app/scheduler.h>
#include <lvgl_window_manager/dialog.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

namespace maps {

namespace {

constexpr int OPEN = 0;
constexpr int ANSWERED = 1;
/** The owner is gone: the dialog's answer frees the state */
constexpr int ABANDONED = 2;

/** Copies text, cut at a character boundary when it doesn't fit, so the copy stays valid UTF-8 */
void copyText(char* out, size_t size, const char* text) {
    size_t length = strlen(text);
    if (length >= size) {
        length = size - 1;
        // Back to the first byte of the character that was cut, which goes too
        while (length > 0 && (static_cast<uint8_t>(text[length]) & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(out, text, length);
    out[length] = '\0';
}

} // namespace

struct WindowDialog::Pending {
    std::atomic<int> state { OPEN };
    Result result;
};

WindowDialog::~WindowDialog() {
    if (pending == nullptr) {
        return;
    }
    int expected = OPEN;
    if (!pending->state.compare_exchange_strong(expected, ABANDONED)) {
        pending->~Pending();
        largeFree(pending);
    }
    pending = nullptr;
}

WindowDialog::Pending* WindowDialog::begin() {
    if (pending != nullptr) {
        return nullptr;
    }
    void* memory = largeAlloc(sizeof(Pending));
    return memory != nullptr ? new (memory) Pending() : nullptr;
}

bool WindowDialog::started(Pending* state, bool shown) {
    if (!shown) {
        state->~Pending();
        largeFree(state);
        return false;
    }
    pending = state;
    return true;
}

bool WindowDialog::openInput(const char* title, const char* message, const char* text) {
    Pending* state = begin();
    if (state == nullptr) {
        return false;
    }
    const error_t error = window_manager_input_dialog(app_scheduler_current_app_id(), title, message, text, "OK", "Cancel", onInput, state);
    return started(state, error == ERROR_NONE);
}

bool WindowDialog::openAlert(const char* title, const char* message, const char* confirmLabel) {
    Pending* state = begin();
    if (state == nullptr) {
        return false;
    }
    const char* buttons[] = { confirmLabel, "Cancel" };
    const error_t error = window_manager_alert_dialog(app_scheduler_current_app_id(), title, message, buttons, 2, onAlert, state);
    return started(state, error == ERROR_NONE);
}

bool WindowDialog::openSelection(const char* title, const char* const* items, uint32_t count) {
    Pending* state = begin();
    if (state == nullptr) {
        return false;
    }
    const error_t error = window_manager_selection_dialog(app_scheduler_current_app_id(), title, items, count, onSelection, state);
    return started(state, error == ERROR_NONE);
}

bool WindowDialog::takeResult(Result& result) {
    if (pending == nullptr || pending->state.load(std::memory_order_acquire) != ANSWERED) {
        return false;
    }
    result = pending->result;
    pending->~Pending();
    largeFree(pending);
    pending = nullptr;
    return true;
}

void WindowDialog::answer(Pending* state) {
    int expected = OPEN;
    if (!state->state.compare_exchange_strong(expected, ANSWERED, std::memory_order_acq_rel)) {
        state->~Pending();
        largeFree(state);
    }
}

void WindowDialog::onInput(bool confirmed, const char* text, void* userData) {
    auto* state = static_cast<Pending*>(userData);
    state->result.confirmed = confirmed;
    copyText(state->result.text, sizeof(state->result.text), text != nullptr ? text : "");
    answer(state);
}

void WindowDialog::onAlert(int32_t button, void* userData) {
    auto* state = static_cast<Pending*>(userData);
    state->result.confirmed = button == 0;
    answer(state);
}

void WindowDialog::onSelection(int32_t item, void* userData) {
    auto* state = static_cast<Pending*>(userData);
    state->result.confirmed = item >= 0;
    state->result.item = item;
    answer(state);
}

} // namespace maps
