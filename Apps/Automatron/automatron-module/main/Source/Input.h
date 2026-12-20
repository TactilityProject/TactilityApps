// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/error.h>

#include <cstdint>

/** Virtual touch and keyboard devices that LVGL reads like real ones */
struct Input;

error_t inputRegisterDrivers();
/** @retval ERROR_RESOURCE_BUSY a device is still in use, so the drivers stay registered */
error_t inputUnregisterDrivers();

/**
 * The input that holds the keyboard. It lives from module start to stop, because some apps only look for keyboards when they start.
 * The touch device of a session goes away with the session.
 */
Input* inputKeyboard();

Input* inputAlloc();
/**
 * Removes the devices that were created and frees @a input. When a device is still in use, the module keeps
 * @a input and frees it on a later call, or when it stops.
 */
void inputFree(Input* input);

/** Creates the touch device on first use. A touch device changes how apps handle focus, so it only exists when needed. */
error_t inputEnsureTouch(Input* input);
error_t inputEnsureKeyboard(Input* input);

/** @a x and @a y are coordinates of the unrotated display */
void inputTouchSet(Input* input, bool pressed, int32_t x, int32_t y);
/** @return false when the queue is full */
bool inputKeyQueue(Input* input, uint32_t codepoint, bool pressed);
/** Drops the queued keys. A key that was read as pressed gets a release, so it doesn't stay down. */
void inputKeysClear(Input* input);
bool inputKeysPending(Input* input);
