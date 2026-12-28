// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace maps {

/**
 * The window manager's dialogs over the app's window: text input, alert and selection. One is open at a time.
 * The dialog answers on its own task, the map's loop takes the answer with takeResult().
 */
class WindowDialog {
public:
    static constexpr size_t TEXT_SIZE = 64;

    struct Result {
        /** OK, the confirm button, or an item was chosen */
        bool confirmed = false;
        /** The chosen item of a selection */
        int32_t item = -1;
        /** The entered text of a text input */
        char text[TEXT_SIZE] = "";
    };

    ~WindowDialog();
    /** These are called from the app's task. False when the dialog could not be shown. */
    bool openInput(const char* title, const char* message, const char* text);
    /** Buttons: confirmLabel and Cancel. */
    bool openAlert(const char* title, const char* message, const char* confirmLabel);
    bool openSelection(const char* title, const char* const* items, uint32_t count);
    bool isOpen() const { return pending != nullptr; }
    /** True once the dialog closed. */
    bool takeResult(Result& result);

private:
    struct Pending;
    Pending* begin();
    bool started(Pending* state, bool shown);
    static void answer(Pending* state);
    static void onInput(bool confirmed, const char* text, void* userData);
    static void onAlert(int32_t button, void* userData);
    static void onSelection(int32_t item, void* userData);

    Pending* pending = nullptr;
};

} // namespace maps
