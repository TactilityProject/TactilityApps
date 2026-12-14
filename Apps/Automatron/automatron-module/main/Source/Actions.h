// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Session.h"

/** The functions of AutomatronApi, see automatron.h */

error_t actionSessionCreate(AutomatronOutputFn output, void* context, AutomatronSession** outSession);
void actionSessionDestroy(AutomatronSession* session);
void actionSetTimeout(AutomatronSession* session, uint32_t timeoutMs);
const char* actionGetLastError(AutomatronSession* session);

error_t actionAppStart(AutomatronSession* session, const char* appId, int argc, const char* const argv[]);
error_t actionAppStop(AutomatronSession* session, const char* appId);
error_t actionWaitApp(AutomatronSession* session, const char* appId, uint32_t timeoutMs);
bool actionIsAppShown(AutomatronSession* session, const char* appId);
bool actionIsAppRunning(const char* appId);
error_t actionCloseApps(AutomatronSession* session);
error_t actionWaitAppRunning(AutomatronSession* session, const char* appId, bool running, uint32_t timeoutMs);

error_t actionFind(AutomatronSession* session, const char* selector, AutomatronObjectInfo* outInfo);
/** Finds the first match like actionFind() and compares its complete text, which @a outInfo holds truncated */
error_t actionFindText(AutomatronSession* session, const char* selector, const char* expected, AutomatronObjectInfo* outInfo, bool* outEqual);
error_t actionCount(AutomatronSession* session, const char* selector, size_t* outCount);
error_t actionWaitFor(AutomatronSession* session, const char* selector, bool present, uint32_t timeoutMs);
error_t actionWaitSettled(AutomatronSession* session, uint32_t quietMs, uint32_t timeoutMs);

error_t actionClick(AutomatronSession* session, const char* selector);
error_t actionLongPress(AutomatronSession* session, const char* selector);
error_t actionTap(AutomatronSession* session, int32_t x, int32_t y);
error_t actionSwipe(AutomatronSession* session, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t durationMs);
error_t actionTypeText(AutomatronSession* session, const char* text);
error_t actionKey(AutomatronSession* session, uint32_t codepoint);
error_t actionSetText(AutomatronSession* session, const char* selector, const char* text);

error_t actionDump(AutomatronSession* session, const char* selector);

bool actionCheck(AutomatronSession* session, bool ok, const char* description);
void actionGetResults(AutomatronSession* session, uint32_t* outPassed, uint32_t* outFailed);
