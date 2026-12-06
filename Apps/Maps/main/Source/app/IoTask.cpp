// SPDX-License-Identifier: GPL-3.0-or-later
#include "IoTask.h"
#include "EspCompat.h"
#include "Threads.h"

#include "../platform/Platform.h"

#include <cstdio>
#include <initializer_list>

namespace maps {

namespace {

/** Jobs run on this stack: folder walks, meta.json text (1 KB) parsed with sscanf, FatFs long names, paths. */
constexpr uint32_t TASK_STACK = 8192;
/**
 * The same as the app task and the render lanes. The SD card driver keeps the CPU busy while it transfers,
 * and on the T-Deck the display shares the SPI bus, so a higher priority starved drawing (frames of 1-3 s).
 */
constexpr UBaseType_t TASK_PRIORITY = 4;
/** Longer jobs are logged, they hold up everything behind them. */
constexpr uint32_t SLOW_JOB_MS = 300;

} // namespace

bool IoTask::start() {
    mutex = xSemaphoreCreateMutex();
    wake = xSemaphoreCreateCounting(64, 0);
    stopped = xSemaphoreCreateBinary();
    if (mutex == nullptr || wake == nullptr || stopped == nullptr) {
        return false;
    }
    stopRequested = false;
    // Not pinned, so it never takes a core from one render lane only
    task = startThread("maps-io", TASK_STACK, taskMain, this, TASK_PRIORITY, tskNO_AFFINITY, false);
    if (task == nullptr) {
        return false;
    }
    runningTask = true;
    // Job addresses in the log are matched against the ELF's symbols through this one
    logInfo("I/O task started, taskMain at %p", reinterpret_cast<void*>(&IoTask::taskMain));
    return true;
}

void IoTask::stop() {
    if (task != nullptr) {
        stopRequested = true;
        xSemaphoreGive(wake);
        xSemaphoreTake(stopped, portMAX_DELAY);
        joinThread(task);
        task = nullptr;
    }
    runningTask = false;
    for (SemaphoreHandle_t* handle : { &mutex, &wake, &stopped }) {
        if (*handle != nullptr) {
            vSemaphoreDelete(*handle);
            *handle = nullptr;
        }
    }
}

int32_t IoTask::taskMain(void* context) {
    auto* io = static_cast<IoTask*>(context);
    io->loop();
    xSemaphoreGive(io->stopped);
    return 0;
}

bool IoTask::run(IoPriority priority, IoJob job, void* context) {
    if (!runningTask) {
        return false;
    }
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    if (done == nullptr) {
        return false;
    }
    Request request { job, context, done, false, nowMs(), prefetchGeneration.load() };
    xSemaphoreTake(mutex, portMAX_DELAY);
    // Checked under the mutex: the task's last drain clears it there, so no request is queued after it
    const bool accepted = runningTask;
    const bool queued = accepted && queue.push(&request, priority);
    xSemaphoreGive(mutex);
    if (!accepted) {
        vSemaphoreDelete(done);
        return false;
    }
    if (!queued) {
        vSemaphoreDelete(done);
        logError("I/O queue full");
        return false;
    }
    xSemaphoreGive(wake);
    xSemaphoreTake(done, portMAX_DELAY);
    vSemaphoreDelete(done);
    return request.result;
}

void IoTask::waitWhileHeld() {
    // A frame goes to the display in strips, each of which waited for a whole card chunk: 150-250 ms per frame
    for (int wait = 0; held && !stopRequested && wait < MAX_HOLD_MS / 5; wait++) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

bool IoTask::shouldYield() const {
    if (running == IoPriority::Visible) {
        return false;
    }
    if (running == IoPriority::Prefetch && runningGeneration != prefetchGeneration.load()) {
        return true;
    }
    xSemaphoreTake(mutex, portMAX_DELAY);
    const bool urgent = queue.hasMoreUrgent(running);
    xSemaphoreGive(mutex);
    return urgent;
}

void IoTask::loop() {
    while (true) {
        xSemaphoreTake(wake, portMAX_DELAY);
        while (true) {
            Request* request = nullptr;
            IoPriority priority = IoPriority::Background;
            xSemaphoreTake(mutex, portMAX_DELAY);
            queue.pop(request, &priority);
            xSemaphoreGive(mutex);
            if (request == nullptr) {
                break;
            }
            waitWhileHeld();
            if (stopRequested) {
                request->result = false;
            } else {
                running = priority;
                runningGeneration = request->prefetchGeneration;
                runningYielded = false;
                if (priority == IoPriority::Visible) {
                    const uint32_t waited = nowMs() - request->queuedAt;
                    longestVisibleWait = waited > longestVisibleWait ? waited : longestVisibleWait;
                }
                // A prefetch cancelled while it waited does not start
                if (priority == IoPriority::Prefetch && runningGeneration != prefetchGeneration.load()) {
                    runningYielded = true;
                    request->result = false;
                } else {
                    const uint32_t started = nowMs();
                    request->result = request->job(*this, request->context);
                    const uint32_t took = nowMs() - started;
                    if (took > SLOW_JOB_MS) {
                        logInfo("Slow I/O job %u ms (priority %d, waited %u ms, job %p)", took, static_cast<int>(priority), started - request->queuedAt,
                            reinterpret_cast<void*>(request->job));
                    }
                }
                running = IoPriority::Background;
            }
            xSemaphoreGive(request->done);
        }
        if (stopRequested) {
            // The last drain: a request queued since the loop above fails here instead of waiting for ever
            xSemaphoreTake(mutex, portMAX_DELAY);
            runningTask = false;
            for (;;) {
                Request* late = nullptr;
                queue.pop(late, nullptr);
                if (late == nullptr) {
                    break;
                }
                late->result = false;
                xSemaphoreGive(late->done);
            }
            xSemaphoreGive(mutex);
            break;
        }
    }
}

bool IoTask::readFile(const char* path, FileBuffer& buffer, size_t limit) {
    buffer.clear();
    FILE* file = fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }
    bool ok = fseek(file, 0, SEEK_END) == 0;
    long size = ok ? ftell(file) : -1;
    if (limit > 0) {
        ok = ok && size >= static_cast<long>(limit);
        size = static_cast<long>(limit);
    }
    ok = ok && size > 0 && fseek(file, 0, SEEK_SET) == 0 && buffer.reserve(static_cast<size_t>(size));
    size_t done = 0;
    while (ok && done < static_cast<size_t>(size)) {
        if (done > 0 && shouldYield()) {
            markYielded();
            ok = false;
            break;
        }
        if (done > 0) {
            // Between chunks the display gets the shared SPI bus
            vTaskDelay(1);
        }
        waitWhileHeld();
        const size_t wanted = static_cast<size_t>(size) - done < CHUNK_BYTES ? static_cast<size_t>(size) - done : CHUNK_BYTES;
        const size_t count = fread(buffer.writable() + done, 1, wanted, file);
        ok = count == wanted;
        done += count;
    }
    fclose(file);
    if (ok) {
        buffer.setSize(done);
    }
    return ok;
}

bool IoTask::writeFile(const char* path, const char* temporaryPath, const uint8_t* bytes, size_t size, bool canYield) {
    const uint8_t* parts[1] = { bytes };
    const size_t sizes[1] = { size };
    return writeParts(path, temporaryPath, parts, sizes, 1, canYield);
}

bool IoTask::writeFile(const char* path, const char* temporaryPath, const ChunkedBody& body, bool canYield) {
    const uint8_t* parts[ChunkedBody::MAX_CHUNKS];
    size_t sizes[ChunkedBody::MAX_CHUNKS];
    const int count = body.chunkCount();
    for (int i = 0; i < count; i++) {
        parts[i] = body.chunk(i);
        sizes[i] = body.chunkSize(i);
    }
    return writeParts(path, temporaryPath, parts, sizes, count, canYield);
}

bool IoTask::writeParts(const char* path, const char* temporaryPath, const uint8_t* const* parts, const size_t* sizes, int partCount,
    bool canYield) {
    FILE* file = fopen(temporaryPath, "wb");
    if (file == nullptr) {
        return false;
    }
    bool ok = true;
    bool started = false;
    for (int part = 0; ok && part < partCount; part++) {
        size_t done = 0;
        while (ok && done < sizes[part]) {
            if (canYield && started && shouldYield()) {
                markYielded();
                ok = false;
                break;
            }
            if (started) {
                vTaskDelay(1);
            }
            waitWhileHeld();
            const size_t count = sizes[part] - done < CHUNK_BYTES ? sizes[part] - done : CHUNK_BYTES;
            ok = fwrite(parts[part] + done, 1, count, file) == count;
            done += count;
            started = true;
        }
    }
    ok = fclose(file) == 0 && ok;
    // Most files are new: the old one is only removed when the rename finds it, each FAT operation holds the card
    if (ok && rename(temporaryPath, path) != 0) {
        remove(path);
        ok = rename(temporaryPath, path) == 0;
    }
    if (!ok) {
        remove(temporaryPath);
    }
    return ok;
}

} // namespace maps
