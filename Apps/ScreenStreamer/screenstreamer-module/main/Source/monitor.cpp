// SPDX-License-Identifier: GPL-3.0-only
// DisplayLink and GUD protocol handling adapted from Tab5-Screen-Streamer (MIT,
// Copyright (c) 2026 Hiroki Kawakami). DisplayLink renders through cached 256x32 tiles
// and asynchronous PPA blits into StreamPanel's back framebuffer; GUD and the waiting/
// overlay paths use StreamPanel's logical landscape canvas.
#include "monitor.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>

#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <driver/ppa.h>

#include <tactility/freertos/freertos.h>
#include <tactility/freertos/queue.h>
#include <tactility/freertos/semphr.h>
#include <tactility/freertos/task.h>

#include "displaylink.hpp"
#include "gud.hpp"
#include "usb_device_vendor.hpp"

// Tactility builds app modules with -Og for debugger-friendly code, but the DisplayLink
// compressed-bitstream decoder is CPU-bound (the original firmware spends ~1s of CPU per
// second of full-screen video in it). Optimize this translation unit fully.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O3")
#endif

namespace {

constexpr int kLogicalWidth = 1280;
constexpr int kLogicalHeight = 720;
constexpr uint8_t kRequestTypeMask = 0x60;
constexpr uint8_t kRequestTypeVendor = 0x40;
constexpr uint8_t kDirectionIn = 0x80;
constexpr size_t kBufferAlignment = 128;

// Presents pending canvas/direct work from its own task every 2 ms, and skips presenting
// while the menu overlay is visible (updates keep going into the canvas and are shown
// when it closes). DisplayLink commits present directly from the parser worker.
struct MonitorPresenter {
    MonitorEnvironment* env = nullptr;
    TaskHandle_t task = nullptr;
    SemaphoreHandle_t exited = nullptr;
    std::atomic<bool> dirty{false};
    std::atomic<bool> running{false};

    static void task_main(void* arg) {
        auto* self = static_cast<MonitorPresenter*>(arg);
        while (self->running.load()) {
            if (!self->env->overlay_visible() && self->dirty.exchange(false)) {
                bool retry = false;
                {
                    std::lock_guard<std::mutex> lock(*self->env->panel_mutex);
                    retry = self->env->panel->monitor_present();
                }
                if (retry) self->dirty = true;
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        xSemaphoreGive(self->exited);
        vTaskDelete(nullptr);
    }

    bool start() {
        exited = xSemaphoreCreateBinary();
        if (exited == nullptr) return false;
        running = true;
        if (xTaskCreatePinnedToCore(task_main, "tab5monitor", 4096, this, 5, &task, 0) != pdPASS) {
            running = false;
            vSemaphoreDelete(exited);
            exited = nullptr;
            return false;
        }
        return true;
    }

    void stop() {
        if (task == nullptr) return;
        running = false;
        if (exited != nullptr) xSemaphoreTake(exited, portMAX_DELAY);
        task = nullptr;
        if (exited != nullptr) {
            vSemaphoreDelete(exited);
            exited = nullptr;
        }
    }

    void mark_dirty() { dirty = true; }
};

// The adapter's 16 MiB of graphics memory, sparse in 64 KiB pages.
class DisplayLinkMemory {
public:
    ~DisplayLinkMemory() { clear(); }
    DisplayLinkMemory(const DisplayLinkMemory&) = delete;
    DisplayLinkMemory& operator=(const DisplayLinkMemory&) = delete;
    DisplayLinkMemory() = default;

    void clear() {
        for (int i = 0; i < kPages; i++) {
            if (block_of(i) < 0) heap_caps_free(pages_[i]);
            pages_[i] = nullptr;
        }
        for (Block& block : blocks_) {
            heap_caps_free(block.data);
            block = {};
        }
    }

    void write16(uint32_t address, uint16_t value) {
        address &= kAddressMask;
        uint8_t* p = pages_[address >> kPageShift];
        if (!p) {
            if (!value) return;
            p = page(address);
            if (!p) return;
        }
        memcpy(p + (address & (kPageBytes - 1)), &value, sizeof(value));
    }

    void copy(uint32_t target, uint32_t source, uint32_t bytes) {
        while (bytes) {
            target &= kAddressMask;
            source &= kAddressMask;
            const uint32_t to = target & (kPageBytes - 1);
            const uint32_t from = source & (kPageBytes - 1);
            const uint32_t n = std::min({bytes, kPageBytes - to, kPageBytes - from});
            const uint8_t* src = pages_[source >> kPageShift];
            uint8_t* dst = pages_[target >> kPageShift];
            if (src) {
                if (!dst) dst = page(target);
                if (dst) memmove(dst + to, src + from, n);
            } else if (dst) {
                memset(dst + to, 0, n);
            }
            target += n;
            source += n;
            bytes -= n;
        }
    }

    void read(uint32_t address, uint8_t* data, uint32_t bytes) const {
        while (bytes) {
            address &= kAddressMask;
            const uint32_t offset = address & (kPageBytes - 1);
            const uint32_t n = std::min(bytes, kPageBytes - offset);
            const uint8_t* src = pages_[address >> kPageShift];
            if (src) memcpy(data, src + offset, n);
            else memset(data, 0, n);
            address += n;
            data += n;
            bytes -= n;
        }
    }

    uint8_t* span(uint32_t address, uint32_t bytes) {
        address &= kAddressMask;
        const uint32_t offset = address & (kPageBytes - 1);
        uint8_t* p = pages_[address >> kPageShift];
        return p && offset + bytes <= kPageBytes ? p + offset : nullptr;
    }

    void write(uint32_t address, const uint8_t* data, uint32_t bytes) {
        while (bytes) {
            address &= kAddressMask;
            const uint32_t offset = address & (kPageBytes - 1);
            const uint32_t n = std::min(bytes, kPageBytes - offset);
            uint8_t* dst = page(address);
            if (dst) memcpy(dst + offset, data, n);
            address += n;
            data += n;
            bytes -= n;
        }
    }

    esp_err_t pin(uint32_t address, uint32_t bytes) {
        address &= kAddressMask;
        const int first = address >> kPageShift;
        const int last = (address + bytes - 1) >> kPageShift;
        if (last >= kPages) return ESP_ERR_INVALID_ARG;
        const int existing = block_of(first);
        if (existing >= 0 && block_of(last) == existing) return ESP_OK;
        for (int page = first; page <= last; page++) {
            if (block_of(page) >= 0) return ESP_ERR_INVALID_STATE;
        }
        int slot = -1;
        for (int i = 0; i < kBlocks; i++) {
            if (!blocks_[i].data) { slot = i; break; }
        }
        if (slot < 0) return ESP_ERR_NO_MEM;
        const int count = last + 1 - first;
        auto* data = static_cast<uint8_t*>(
            heap_caps_aligned_alloc(128, count * kPageBytes, MALLOC_CAP_SPIRAM));
        if (!data) return ESP_ERR_NO_MEM;
        for (int i = 0; i < count; i++) {
            uint8_t*& old = pages_[first + i];
            uint8_t* slice = data + i * kPageBytes;
            if (old) {
                memcpy(slice, old, kPageBytes);
                heap_caps_free(old);
            } else {
                memset(slice, 0, kPageBytes);
            }
            old = slice;
        }
        blocks_[slot] = {data, first, count};
        return ESP_OK;
    }

    uint8_t* contiguous(uint32_t address, uint32_t bytes) const {
        address &= kAddressMask;
        const int first = address >> kPageShift;
        const int last = (address + bytes - 1) >> kPageShift;
        const int block = block_of(first);
        if (block < 0 || last >= blocks_[block].first + blocks_[block].count) return nullptr;
        return pages_[first] + (address & (kPageBytes - 1));
    }

private:
    static constexpr int kPageShift = 16;
    static constexpr uint32_t kPageBytes = 1 << kPageShift;
    static constexpr uint32_t kAddressMask = 0xffffff;
    static constexpr int kPages = 256;
    static constexpr int kBlocks = 4;
    struct Block {
        uint8_t* data = nullptr;
        int first = 0;
        int count = 0;
    };

    int block_of(int page) const {
        for (int i = 0; i < kBlocks; i++) {
            if (blocks_[i].data && page >= blocks_[i].first &&
                page < blocks_[i].first + blocks_[i].count) return i;
        }
        return -1;
    }

    uint8_t* page(uint32_t address) {
        uint8_t*& p = pages_[(address & kAddressMask) >> kPageShift];
        if (p) return p;
        p = static_cast<uint8_t*>(heap_caps_calloc(1, kPageBytes, MALLOC_CAP_SPIRAM));
        if (!p) ESP_LOGE("dl_memory", "no memory for graphics page");
        return p;
    }

    uint8_t* pages_[kPages] = {};
    Block blocks_[kBlocks] = {};
};

void build_edid(uint8_t edid[128], int width, int height) {
    static const uint8_t kHeader[] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00};
    static const uint8_t kChromaticity[] = {0xee, 0x91, 0xa3, 0x54, 0x4c,
                                            0x99, 0x26, 0x0f, 0x50, 0x54};
    memset(edid, 0, 128);
    memcpy(edid, kHeader, sizeof(kHeader));
    const uint16_t vendor = ('T' - '@') << 10 | ('S' - '@') << 5 | ('S' - '@');
    edid[8] = vendor >> 8;
    edid[9] = vendor & 0xff;
    edid[10] = 0x05;
    edid[16] = 1;
    edid[17] = 2026 - 1990;
    edid[18] = 1;
    edid[19] = 3;
    edid[20] = 0x80;
    const bool landscape = width > height;
    edid[21] = landscape ? 11 : 6;
    edid[22] = landscape ? 6 : 11;
    edid[23] = 120;
    edid[24] = 0x0a;
    memcpy(edid + 25, kChromaticity, sizeof(kChromaticity));
    for (int i = 38; i < 54; i++) edid[i] = 0x01;

    const int hblank = 80, hfront = 8, hsync = 32;
    const int vblank = 20, vfront = 3, vsync = 5;
    const uint32_t clock = (width + hblank) * (height + vblank) * 60 / 10000;
    const int hmm = landscape ? 110 : 62, vmm = landscape ? 62 : 110;
    uint8_t* d = edid + 54;
    d[0] = clock & 0xff;
    d[1] = clock >> 8;
    d[2] = width & 0xff;
    d[3] = hblank & 0xff;
    d[4] = (width >> 8) << 4 | hblank >> 8;
    d[5] = height & 0xff;
    d[6] = vblank & 0xff;
    d[7] = (height >> 8) << 4 | vblank >> 8;
    d[8] = hfront;
    d[9] = hsync;
    d[10] = (vfront & 0xf) << 4 | (vsync & 0xf);
    d[11] = 0;
    d[12] = hmm & 0xff;
    d[13] = vmm & 0xff;
    d[14] = (hmm >> 8) << 4 | vmm >> 8;
    d[17] = 0x1e;

    static const char kName[] = "Tab5\n       ";
    d = edid + 72;
    d[3] = 0xfc;
    memcpy(d + 5, kName, 13);
    d = edid + 90;
    d[3] = 0x10;
    d = edid + 108;
    d[3] = 0x10;

    uint8_t sum = 0;
    for (int i = 0; i < 127; i++) sum += edid[i];
    edid[127] = -sum;
}

}  // namespace

// ---------------------------------------------------------------------------
// DisplayLink
// ---------------------------------------------------------------------------

struct DisplayLinkMonitor::Impl {
    static constexpr int kSlots = 8;
    static constexpr uint32_t kSlotBytes = 16384;
    static constexpr uint32_t kAddressMask = 0xffffff;
    static constexpr int kRegions = 4;

    struct Slot {
        usb_device::Transfer transfer = {};
        Impl* owner = nullptr;
        std::atomic<bool> busy{false};
        uint8_t* data = nullptr;
    };

    struct Job {
        Slot* slot = nullptr;
        uint32_t length = 0;
        bool reset = false;
    };

    static constexpr int kQueueLength = 16;
    static constexpr int kTaskPriority = 6;
    static constexpr int kTaskCore = 0;
    static constexpr uint32_t kTaskStackBytes = 8192;
    static constexpr int64_t kMaxPresentDelayUs = 33 * 1000;
    static constexpr int kTileWidth = 256;
    static constexpr int kTileRows = 32;
    static constexpr int kMaxWindows = 16;
    static constexpr int kSpareWindows = 1;
    static constexpr int kMaxWriteBacks = 8;

    struct Branch {
        uint16_t color = 0;
        uint16_t jump = 0;
    };

    struct Step {
        uint16_t sums[4] = {};
        uint16_t total = 0;
        uint16_t pixels = 0;
        uint32_t next = 0;
    };

    enum class State : uint8_t {
        Idle,
        Command,
        Header,
        RawPixels,
        RunCount,
        RunPixel,
        SpanCount,
        SpanPixels,
        RepeatCount,
        TableEntries,
        Bits,
    };

    MonitorEnvironment env;
    MonitorPresenter presenter;
    DisplayLinkMemory vram;
    uint8_t* memory = nullptr;
    uint8_t edid[128] = {};
    std::shared_ptr<usb_device::Vendor> vendor;
    Slot slots[kSlots] = {};
    QueueHandle_t queue = nullptr;
    TaskHandle_t task = nullptr;
    SemaphoreHandle_t exited = nullptr;
    std::atomic<bool> worker_running{false};
    int64_t dirty_since_us = 0;
    bool commit_pending = false;
    std::atomic<bool> configured{false};
    std::atomic<bool> streaming{false};
    bool reported_configured = false;
    bool reported_streaming = false;

    State state = State::Idle;
    uint8_t command = 0;
    uint8_t header[9] = {};
    uint8_t header_bytes = 0;
    uint8_t header_length = 0;
    uint8_t pixel_bytes = 2;
    uint8_t pixel_high = 0;
    bool pixel_half = false;
    uint16_t pixel = 0;
    uint32_t address = 0;
    uint32_t total = 0;
    uint32_t written = 0;
    uint32_t count = 0;
    uint8_t* out = nullptr;
    uint8_t* out_end = nullptr;
    Branch* table = nullptr;
    Step* steps = nullptr;
    Step* steps8 = nullptr;
    const Step* active_steps = nullptr;
    uint16_t table_states = 0;
    uint16_t table_loaded = 0;
    uint16_t table_state = 0;
    uint16_t color = 0;
    uint8_t registers[256] = {};
    bool locked = false;
    bool blank = true;

    int width = 0;
    int height = 0;
    uint32_t stride16 = 0;
    uint32_t base16 = 0;
    struct Region {
        uint32_t base = 0;
        int first = 0x7fffffff;
        int last = -1;
        uint32_t used = 0;
    };
    struct Window {
        uint8_t* pixels = nullptr;
        int region = 0;
        int row = 0;
        int x = 0;
        int width = 0;
        int rows = 0;
        int dirty_first = 0x7fffffff;
        int dirty_last = -1;
        uint32_t used = 0;
        uint32_t loaded = 0;
        uint32_t read_until = 0;
        bool blitted = false;
        int16_t left[kTileRows] = {};
        int16_t right[kTileRows] = {};
        bool valid = false;
    };
    struct Spare {
        uint8_t* pixels = nullptr;
        uint32_t read_until = 0;
        bool blitted = false;
    };
    struct WriteBack {
        uint32_t sequence = 0;
        int region = 0;
        int first = 0;
        int last = 0;
    };
    Region regions[kRegions] = {};
    uint32_t region_clock = 0;
    int shown = -1;
    Window windows[kMaxWindows] = {};
    Spare spares[kSpareWindows] = {};
    int window_count = 0;
    uint32_t window_clock = 0;
    static constexpr int kMaxTiles = kMaxWindows + kSpareWindows;
    uint8_t* tile_buffers[kMaxTiles] = {};
    int tile_buffer_count = 0;
    ppa_client_handle_t copier = nullptr;
    SemaphoreHandle_t write_backs_done = nullptr;
    WriteBack write_backs[kMaxWriteBacks] = {};
    uint32_t write_backs_sent = 0;
    uint32_t write_backs_done_count = 0;

    static constexpr int kStepBits = 4;
    static constexpr int kStepValues = 1 << kStepBits;

    Impl(MonitorEnvironment environment) : env(std::move(environment)) {
        presenter.env = &env;
        build_edid(edid, kLogicalWidth, kLogicalHeight);
    }

    ~Impl() {
        stop_worker();
        free_resources();
    }

    bool start_worker() {
        queue = xQueueCreate(kQueueLength, sizeof(Job));
        exited = xSemaphoreCreateBinary();
        if (queue == nullptr || exited == nullptr) {
            if (queue != nullptr) vQueueDelete(queue);
            if (exited != nullptr) vSemaphoreDelete(exited);
            queue = nullptr;
            exited = nullptr;
            return false;
        }
        worker_running = true;
        if (xTaskCreatePinnedToCore(worker_task, "tab5dl_parse", kTaskStackBytes, this,
                                    kTaskPriority, &task, kTaskCore) != pdPASS) {
            worker_running = false;
            vQueueDelete(queue);
            vSemaphoreDelete(exited);
            queue = nullptr;
            exited = nullptr;
            task = nullptr;
            return false;
        }
        return true;
    }

    void stop_worker() {
        if (task == nullptr) return;
        worker_running = false;
        if (exited != nullptr) xSemaphoreTake(exited, portMAX_DELAY);
        task = nullptr;
        if (queue != nullptr) {
            vQueueDelete(queue);
            queue = nullptr;
        }
        if (exited != nullptr) {
            vSemaphoreDelete(exited);
            exited = nullptr;
        }
    }

    static void worker_task(void* arg) {
        auto* self = static_cast<Impl*>(arg);
        for (;;) {
            Job job = {};
            if (xQueueReceive(self->queue, &job, pdMS_TO_TICKS(10)) != pdTRUE) {
                if (!self->worker_running.load()) break;
                continue;
            }
            if (job.reset) {
                self->reset_all();
                continue;
            }
            if (!self->worker_running.load()) {
                if (job.slot != nullptr) job.slot->busy = false;
                break;
            }
            if (job.slot != nullptr) {
                self->parse(job.slot->data, job.length);
                self->finish_slot(*job.slot);
            }
            if (self->pending() &&
                (uxQueueMessagesWaiting(self->queue) == 0 ||
                 esp_timer_get_time() - self->dirty_since_us >= kMaxPresentDelayUs)) {
                if (self->state == State::Idle) {
                    self->commit();
                } else {
                    self->commit_pending = true;
                }
            }
            if (self->state == State::Idle && self->commit_pending) {
                self->commit_pending = false;
                self->commit();
            }
        }
        xSemaphoreGive(self->exited);
        vTaskDelete(nullptr);
    }

    void finish_slot(Slot& slot) {
        slot.busy = false;
        if (configured.load() && worker_running.load()) submit_slot(slot);
    }

    void reset_all() {
        reset_stream();
        for (Window& window : windows) window.valid = false;
        wait_write_backs();
        vram.clear();
        shown = -1;
        width = height = 0;
        stride16 = base16 = 0;
        dirty_since_us = 0;
        commit_pending = false;
        for (Region& region : regions) region = {};
        restore_display_power();
    }

    void restore_display_power() {
        blank = false;
        registers[displaylink::kBlankMode] = displaylink::kBlankModeOn;
        if (env.display_power) env.display_power(true);
    }

    void report(bool force = false) {
        const bool c = configured.load();
        const bool s = streaming.load();
        if (!force && c == reported_configured && s == reported_streaming) return;
        reported_configured = c;
        reported_streaming = s;
        if (env.status_changed) env.status_changed(c, s);
    }

    void show_waiting(bool connected) {
        if (env.panel && env.panel_mutex) {
            std::lock_guard<std::mutex> lock(*env.panel_mutex);
            env.panel->monitor_show_waiting(connected);
        }
        presenter.mark_dirty();
    }

    void submit_slot(Slot& slot) {
        if (!configured.load() || !vendor) {
            slot.busy = false;
            return;
        }
        if (slot.busy.exchange(true)) return;
        const esp_err_t err = vendor->out().submit(&slot.transfer);
        if (err != ESP_OK) {
            slot.busy = false;
            if (err != ESP_ERR_INVALID_STATE) {
                ESP_LOGW("displaylink", "submit: %s", esp_err_to_name(err));
            }
        }
    }

    void reset_stream() {
        state = State::Idle;
        header_bytes = 0;
        pixel_half = false;
        out = nullptr;
        out_end = nullptr;
    }

    int region_of(uint32_t addr, uint32_t* offset) const {
        if (!stride16 || !width || !height) return -1;
        const uint32_t size = stride16 * static_cast<uint32_t>(height);
        for (int i = 0; i < kRegions; i++) {
            if (!regions[i].used) continue;
            const uint32_t at = (addr - regions[i].base) & kAddressMask;
            if (at < size) {
                if (offset) *offset = at;
                return i;
            }
        }
        return -1;
    }

    bool pending() const {
        if (shown < 0) return false;
        if (regions[shown].first <= regions[shown].last) return true;
        for (const Window& window : windows) {
            if (window.valid && window.region == shown &&
                window.dirty_first <= window.dirty_last) return true;
        }
        return false;
    }

    void mark(uint32_t start, uint32_t bytes) {
        for (uint32_t at = 0; at < bytes;) {
            uint32_t offset = 0;
            const int index = region_of((start + at) & kAddressMask, &offset);
            if (index < 0) { at += 2; continue; }
            Region& region = regions[index];
            const uint32_t size = stride16 * static_cast<uint32_t>(height);
            const uint32_t span = std::min(bytes - at, size - offset);
            if (index == shown && !pending()) dirty_since_us = esp_timer_get_time();
            region.first = std::min<int>(region.first, static_cast<int>(offset / stride16));
            region.last = std::max<int>(region.last, static_cast<int>((offset + span - 1) / stride16));
            at += span;
        }
    }

    static bool IRAM_ATTR write_back_done_cb(ppa_client_handle_t, ppa_event_data_t*, void* done) {
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(done), &woken);
        return woken == pdTRUE;
    }

    void draw(int row, int rows, int x, int width_, const uint8_t* pixels) {
        if (!env.panel || !env.panel_mutex) return;
        if (width != kLogicalWidth || height != kLogicalHeight || stride16 != kLogicalWidth * 2) return;
        if (!pixels) return;
        std::lock_guard<std::mutex> lock(*env.panel_mutex);
        if (env.panel->monitor_direct_active() &&
            env.panel->monitor_blit_async(x, row, width_, rows, pixels)) {
            return;
        }
        env.panel->monitor_blit_rect(x, row, width_, rows, pixels);
    }

    void set_mode_size(int new_width, int new_height) {
        if (new_width == width && new_height == height) return;
        drop_windows();
        wait_write_backs();
        width = new_width;
        height = new_height;
        shown = -1;
        for (Region& region : regions) region = {};
        if (width != kLogicalWidth || height != kLogicalHeight) {
            ESP_LOGW("displaylink", "mode %dx%d not supported", width, height);
        } else {
            ESP_LOGI("displaylink", "mode %dx%d", width, height);
        }
    }

    void commit() {
        if (shown < 0 || !env.panel || !env.panel_mutex) return;
        if (width != kLogicalWidth || height != kLogicalHeight || stride16 != kLogicalWidth * 2) return;
        for (int i = 0; i < window_count; i++) {
            if (windows[i].valid && windows[i].region == shown) flush(windows[i]);
        }
        draw_from_memory(shown);
        dirty_since_us = 0;
        std::lock_guard<std::mutex> lock(*env.panel_mutex);
        env.panel->monitor_present(true);
    }

    void drop_windows() {
        for (int i = 0; i < window_count; i++) {
            flush(windows[i]);
            windows[i].valid = false;
        }
    }

    void setup_windows() {
        if (tile_buffer_count <= kSpareWindows) return;
        drop_windows();
        window_count = std::min(kMaxWindows, tile_buffer_count - kSpareWindows);
        if (window_count < 1) {
            window_count = 0;
            return;
        }
        for (int i = 0; i < window_count + kSpareWindows; i++) {
            uint8_t* pixels = tile_buffers[i];
            if (i < window_count) {
                windows[i].pixels = pixels;
                windows[i].read_until = 0;
                windows[i].blitted = false;
                windows[i].valid = false;
            } else {
                spares[i - window_count] = {pixels, 0, false};
            }
        }
    }

    void load_window(Window& window, int region, int row, int x) {
        window.region = region;
        window.row = row;
        window.x = x;
        window.width = std::min(kTileWidth, width - x);
        window.rows = std::min(kTileRows, height - row);
        window.dirty_first = 0x7fffffff;
        window.dirty_last = -1;
        window.loaded = 0;
        for (int r = 0; r < window.rows; r++) {
            window.left[r] = window.width;
            window.right[r] = 0;
        }
        window.valid = true;
    }

    int window_at(int region, int row, int x) {
        int index = -1;
        int victim = 0;
        for (int i = 0; i < window_count; i++) {
            const Window& window = windows[i];
            if (window.valid && window.region == region && window.row == row && window.x == x) {
                index = i;
                break;
            }
            if (!windows[victim].valid) continue;
            if (!window.valid || window.used < windows[victim].used) victim = i;
        }
        if (index < 0) {
            index = victim;
            Window& window = windows[index];
            flush(window);
            Spare* spare = &spares[0];
            for (int i = 1; i < kSpareWindows; i++) {
                if (spares[i].read_until < spare->read_until) spare = &spares[i];
            }
            std::swap(window.pixels, spare->pixels);
            std::swap(window.read_until, spare->read_until);
            std::swap(window.blitted, spare->blitted);
            release(window.read_until, window.blitted);
            window.read_until = 0;
            window.blitted = false;
            load_window(window, region, row, x);
        }
        windows[index].used = ++window_clock;
        return index;
    }

    void cover(Window& window, int row, int left, int right) {
        if (window.loaded & (1u << row)) return;
        if (window.left[row] >= window.right[row] ||
            (left <= window.right[row] && right >= window.left[row])) {
            window.left[row] = std::min<int>(window.left[row], left);
            window.right[row] = std::max<int>(window.right[row], right);
            return;
        }
        complete(window, row, row);
    }

    void complete(Window& window, int first, int last) {
        bool waited = false;
        const uint32_t start = regions[window.region].base + window.row * stride16 + window.x * 2;
        for (int row = first; row <= last; row++) {
            if (window.loaded & (1u << row)) continue;
            if (!waited) {
                wait_rows(window.region, window.row + first, window.row + last);
                waited = true;
            }
            window.loaded |= 1u << row;
            uint8_t* pixels = window.pixels + static_cast<size_t>(row) * window.width * 2;
            const uint32_t addr = start + row * stride16;
            const int left = window.left[row], right = window.right[row];
            if (left >= right) {
                vram.read(addr, pixels, window.width * 2);
                continue;
            }
            if (left > 0) vram.read(addr, pixels, left * 2);
            if (right < window.width) vram.read(addr + right * 2, pixels + right * 2, (window.width - right) * 2);
        }
    }

    void flush(Window& window) {
        if (!window.valid || window.dirty_first > window.dirty_last) return;
        const int first = window.dirty_first;
        const int rows = window.dirty_last + 1 - first;
        complete(window, 0, window.rows - 1);
        // The PPA driver synchronizes cache ranges for its input/output buffers itself.
        if (window.region == shown) {
            draw(window.row, window.rows, window.x, window.width, window.pixels);
        } else if (window.region >= 0 && window.region < kRegions &&
                   regions[window.region].used) {
            // The hidden region is not drawn now, but the written-back rows must be
            // drawn from memory when the host flips to this region.
            Region& region = regions[window.region];
            region.first = std::min(region.first, window.row + first);
            region.last = std::max(region.last, window.row + first + rows - 1);
        }
        write_back(window, first, rows);
        window.dirty_first = 0x7fffffff;
        window.dirty_last = -1;
    }

    void write_back(Window& window, int first, int rows) {
        const int pitch = window.width * 2;
        const uint8_t* pixels = window.pixels + first * pitch;
        const uint32_t row_start = regions[window.region].base +
                                   static_cast<uint32_t>(window.row + first) * stride16;
        uint8_t* contiguous = copier ? vram.contiguous(row_start, rows * stride16) : nullptr;
        if (contiguous) {
            if (write_backs_sent - write_backs_done_count >= kMaxWriteBacks) {
                wait_write_backs(write_backs_done_count + 1);
            }
            ppa_srm_oper_config_t config = {};
            config.in.buffer = pixels;
            config.in.pic_w = window.width;
            config.in.pic_h = rows;
            config.in.block_w = window.width;
            config.in.block_h = rows;
            config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
            config.out.buffer = contiguous;
            config.out.buffer_size = rows * stride16;
            config.out.pic_w = stride16 / 2;
            config.out.pic_h = rows;
            config.out.block_offset_x = window.x;
            config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
            config.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
            config.scale_x = 1;
            config.scale_y = 1;
            config.mode = PPA_TRANS_MODE_NON_BLOCKING;
            config.user_data = write_backs_done;
            if (ppa_do_scale_rotate_mirror(copier, &config) == ESP_OK) {
                const uint32_t sequence = ++write_backs_sent;
                write_backs[sequence % kMaxWriteBacks] = {sequence, window.region,
                    window.row + first, window.row + first + rows - 1};
                window.read_until = sequence;
                window.blitted = false;
                return;
            }
        }
        wait_write_backs();
        for (int r = 0; r < rows; r++) {
            vram.write(row_start + r * stride16 + window.x * 2, pixels + r * pitch, pitch);
        }
        window.blitted = true;
    }

    void wait_write_backs() { wait_write_backs(write_backs_sent); }

    void wait_write_backs(uint32_t sequence) {
        while (write_backs_done_count < sequence) {
            xSemaphoreTake(write_backs_done, portMAX_DELAY);
            write_backs_done_count++;
        }
    }

    void wait_rows(int region, int first, int last) {
        uint32_t sequence = 0;
        for (uint32_t s = write_backs_done_count + 1; s <= write_backs_sent; s++) {
            const WriteBack& w = write_backs[s % kMaxWriteBacks];
            if (w.region == region && w.first <= last && first <= w.last) sequence = s;
        }
        wait_write_backs(sequence);
    }

    void release(uint32_t read_until, bool blitted) {
        if (blitted) {
            if (env.panel && env.panel_mutex) {
                std::lock_guard<std::mutex> lock(*env.panel_mutex);
                env.panel->monitor_wait_blits();
            }
            return;
        }
        wait_write_backs(read_until);
    }

    void draw_from_memory(int index) {
        Region& region = regions[index];
        const int first = region.first;
        const int last = region.last;
        if (first > last) return;
        if (width == kLogicalWidth && height == kLogicalHeight &&
            stride16 == kLogicalWidth * 2 && env.panel != nullptr && env.panel_mutex != nullptr) {
            const uint32_t full_bytes = stride16 * static_cast<uint32_t>(height);
            uint8_t* base = vram.contiguous(region.base, full_bytes);
            if (base != nullptr) {
                // Tile rows are 32 lines tall; snap the dirty span to whole damage cells.
                const int start_row = first & ~31;
                const int end_row = std::min(height, (last + 32) & ~31);
                if (end_row > start_row) {
                    std::lock_guard<std::mutex> lock(*env.panel_mutex);
                    if (env.panel->monitor_direct_active() &&
                        env.panel->monitor_blit_logical_rows(
                            base, start_row, end_row - start_row)) {
                        region.first = 0x7fffffff;
                        region.last = -1;
                        return;
                    }
                }
            }
        }
        region.first = 0x7fffffff;
        region.last = -1;
        if (window_count == 0) return;
        for (int top = first - first % kTileRows; top <= last; top += kTileRows) {
            for (int x = 0; x < width; x += kTileWidth) {
                Window& window = windows[window_at(index, top, x)];
                if (window.dirty_first <= window.dirty_last) {
                    flush(window);
                    continue;
                }
                complete(window, 0, window.rows - 1);
                draw(window.row, window.rows, window.x, window.width, window.pixels);
                window.blitted = true;
            }
        }
    }

    void invalidate(uint32_t addr, uint32_t bytes) {
        uint32_t offset = 0;
        const int region = region_of(addr, &offset);
        if (region < 0) return;
        const int row0 = static_cast<int>(offset / stride16);
        const int row1 = static_cast<int>((offset + bytes - 1) / stride16);
        const int x0 = row0 == row1 ? static_cast<int>(offset % stride16 / 2) : 0;
        const int x1 = row0 == row1 ? x0 + static_cast<int>((bytes + 1) / 2) : width;
        for (int i = 0; i < window_count; i++) {
            Window& window = windows[i];
            if (!window.valid || window.region != region || row1 < window.row ||
                row0 >= window.row + window.rows || x1 < window.x || x0 >= window.x + window.width) {
                continue;
            }
            flush(window);
            window.valid = false;
        }
    }

    uint32_t here() const {
        return (address + written * pixel_bytes) & kAddressMask;
    }

    void target() {
        out = nullptr;
        out_end = nullptr;
        if (pixel_bytes != 2) return;
        const uint32_t bytes = (total - written) * 2;
        const uint32_t at = here();
        uint32_t offset = 0;
        const int region = region_of(at, &offset);
        if (region >= 0 && window_count > 0) {
            const int row = static_cast<int>(offset / stride16);
            const int x = static_cast<int>(offset % stride16 / 2);
            Window& window = windows[window_at(region, row - row % kTileRows, x - x % kTileWidth)];
            const int at_row = row - window.row;
            const int left = x - window.x;
            if (window.dirty_first > window.dirty_last) {
                if (window.region == shown && !pending()) dirty_since_us = esp_timer_get_time();
            }
            window.dirty_first = std::min(window.dirty_first, at_row);
            window.dirty_last = std::max(window.dirty_last, at_row);
            const uint32_t span = std::min<uint32_t>(bytes, (window.width - left) * 2);
            cover(window, at_row, left, left + span / 2);
            out = window.pixels + (at_row * window.width + left) * 2;
            out_end = out + span;
            return;
        }
        const uint32_t page_left = 0x10000 - (at & 0xffff);
        const uint32_t span = std::min(bytes, page_left);
        out = vram.span(at, span);
        out_end = out ? out + span : nullptr;
    }
    void put(uint16_t value) {
        if (pixel_bytes == 2) {
            if (out != nullptr && out == out_end) target();
            if (out != nullptr) {
                memcpy(out, &value, sizeof(value));
                out += sizeof(value);
            } else {
                vram.write16(here(), value);
            }
        }
        written++;
    }

    void repeat(uint16_t value, uint32_t n) {
        if (pixel_bytes == 1) {
            written += n;
            return;
        }
        bool retargeted = false;
        while (n) {
            if (out == nullptr || out == out_end) {
                put(value);
                n--;
                if (out == nullptr && n && !retargeted) {
                    target();
                    retargeted = true;
                }
                continue;
            }
            auto* dst = reinterpret_cast<uint16_t*>(out);
            const uint32_t pixels = std::min<uint32_t>(n, (out_end - out) / 2);
            for (uint32_t i = 0; i < pixels; i++) dst[i] = value;
            out += pixels * 2;
            written += pixels;
            n -= pixels;
        }
    }

    void finish_write() {
        state = State::Idle;
        if (commit_pending) {
            commit_pending = false;
            commit();
        }
    }

    void show(uint32_t base) {
        if (width <= 0 || height <= 0 || stride16 == 0) return;
        const bool flip = shown >= 0;
        base16 = base;
        int index = -1;
        for (int i = 0; i < kRegions; i++) {
            if (regions[i].used && regions[i].base == base) index = i;
        }
        if (index < 0) {
            index = 0;
            for (int i = 1; i < kRegions; i++) {
                if (regions[i].used < regions[index].used) index = i;
            }
            for (Window& window : windows) {
                if (window.region == index) window.valid = false;
            }
            regions[index] = {base, 0, height - 1, 0};
            wait_write_backs();
            vram.pin(base, stride16 * static_cast<uint32_t>(height));
        }
        regions[index].used = ++region_clock;
        if (index != shown) {
            regions[index].first = 0;
            regions[index].last = height - 1;
        }
        shown = index;
        const bool running = width == kLogicalWidth && height == kLogicalHeight &&
                             stride16 == kLogicalWidth * 2;
        const bool changed = streaming.exchange(running) != running;
        if (running && changed && env.panel != nullptr && env.panel_mutex != nullptr) {
            std::lock_guard<std::mutex> lock(*env.panel_mutex);
            env.panel->monitor_stream_begin();
        }
        if (running && !changed && flip) {
            commit();
        } else if (pending()) {
            dirty_since_us = esp_timer_get_time();
        }
        if (configured.load() && changed) report();
    }

    void apply_registers() {
        const int new_width = registers[displaylink::kHPixels] << 8 |
                              registers[displaylink::kHPixels + 1];
        const int new_height = registers[displaylink::kVPixels] << 8 |
                               registers[displaylink::kVPixels + 1];
        const uint32_t base = registers[displaylink::kBase16] << 16 |
                              registers[displaylink::kBase16 + 1] << 8 |
                              registers[displaylink::kBase16 + 2];
        uint32_t stride = registers[displaylink::kStride16] << 16 |
                          registers[displaylink::kStride16 + 1] << 8 |
                          registers[displaylink::kStride16 + 2];
        if (!stride) stride = static_cast<uint32_t>(new_width) * 2;
        if (new_width && new_height &&
            (new_width != width || new_height != height)) {
            set_mode_size(new_width, new_height);
        }
        if (stride != stride16) {
            drop_windows();
            wait_write_backs();
            stride16 = stride;
            shown = -1;
            for (Region& region : regions) region = {};
            setup_windows();
            if (width && stride16 != static_cast<uint32_t>(width) * 2) {
                ESP_LOGW("displaylink", "stride %u for %d pixels", static_cast<unsigned>(stride16),
                         width);
            }
        }
        if (width > 0 && height > 0 && stride16 == static_cast<uint32_t>(width) * 2 &&
            (shown < 0 || base != base16)) {
            show(base);
        }
        const bool new_blank = registers[displaylink::kBlankMode] != displaylink::kBlankModeOn;
        if (new_blank != blank) {
            blank = new_blank;
            if (env.display_power) env.display_power(!blank);
        }
    }

    void write_register(uint8_t reg, uint8_t value) {
        registers[reg] = value;
        if (reg == displaylink::kVideoLock) {
            locked = value != displaylink::kVideoUnlocked;
            if (!locked) apply_registers();
            return;
        }
        if (!locked) apply_registers();
    }

    void load_table() {
        uint32_t magic = 0;
        memcpy(&magic, header, sizeof(magic));
        const uint16_t states = header[6] << 8 | header[7];
        if (magic != displaylink::kTableMagic || states <= displaylink::kTableStart16 ||
            states > displaylink::kMaxTableStates) {
            ESP_LOGW("displaylink", "table of %u states, magic 0x%08x",
                     static_cast<unsigned>(states), static_cast<unsigned>(magic));
            state = State::Idle;
            return;
        }
        if (states != table_states) {
            heap_caps_free(table);
            heap_caps_free(steps);
            heap_caps_free(steps8);
            const size_t bytes = static_cast<size_t>(states) * kStepValues * sizeof(Step);
            table = static_cast<Branch*>(heap_caps_malloc(states * 2 * sizeof(Branch), MALLOC_CAP_SPIRAM));
            steps = static_cast<Step*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM));
            steps8 = static_cast<Step*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM));
            if (!table || !steps || !steps8) {
                ESP_LOGE("displaylink", "no memory for a table of %u states",
                         static_cast<unsigned>(states));
                heap_caps_free(table);
                heap_caps_free(steps);
                heap_caps_free(steps8);
                table = nullptr;
                steps = nullptr;
                steps8 = nullptr;
            }
            table_states = table ? states : 0;
        }
        table_loaded = 0;
        total = states;
        written = 0;
        header_bytes = 0;
        state = State::TableEntries;
    }

    void table_entry() {
        header_bytes = 0;
        if (table) {
            const uint8_t* e = header;
            Branch* branch = table + written * 2;
            branch[0].color = e[0] << 8 | e[1];
            branch[0].jump = (e[3] & 0x1f) << 4 | e[4] >> 4;
            branch[1].color = e[5] << 8 | e[6];
            branch[1].jump = (e[8] & 0x1f) << 4 | (e[4] & 0xf);
            for (int i = 0; i < 2; i++) {
                if (branch[i].jump >= total) branch[i].jump = 0;
            }
        }
        if (++written < total) return;
        if (table) {
            build_steps(steps, displaylink::kTableStart16);
            build_steps(steps8, displaylink::kTableStart8);
            table_loaded = table_states;
        }
        state = State::Idle;
    }

    void build_steps(Step* dest, uint16_t start) {
        for (uint32_t s = 0; s < table_states; s++) {
            for (int value = 0; value < kStepValues; value++) {
                Step& step = dest[s * kStepValues + value];
                step = {};
                uint16_t at = static_cast<uint16_t>(s);
                uint16_t sum = 0;
                int pixels = 0;
                for (int bit = 0; bit < kStepBits; bit++) {
                    const Branch& branch = table[at * 2 + (value >> bit & 1)];
                    sum += branch.color;
                    at = branch.jump;
                    if (at) continue;
                    step.sums[pixels++] = sum;
                    at = start;
                }
                step.total = sum;
                step.pixels = static_cast<uint16_t>(pixels);
                step.next = at * (kStepValues * sizeof(Step));
            }
        }
    }

    bool pixel_byte(uint8_t byte) {
        if (pixel_bytes == 1) {
            pixel = byte;
            return true;
        }
        if (!pixel_half) {
            pixel_high = byte;
            pixel_half = true;
            return false;
        }
        pixel_half = false;
        pixel = pixel_high << 8 | byte;
        return true;
    }

    __attribute__((noinline)) const uint8_t* bits(const uint8_t* p, const uint8_t* end) {
        using Pixel = uint16_t;
        const auto* step_bytes = reinterpret_cast<const uint8_t*>(active_steps);
        uint32_t next = table_state * (kStepValues * sizeof(Step));
        uint16_t current_color = color;
        uint32_t left = total - written;
        auto* dst = reinterpret_cast<Pixel*>(out);
        uint32_t room = out ? (out_end - out) / sizeof(Pixel) : 0;
        auto step_at = [step_bytes](uint32_t at, uint32_t value) -> const Step& {
            return *reinterpret_cast<const Step*>(step_bytes + at +
                                                  (value & (kStepValues - 1)) * sizeof(Step));
        };
        for (;; p++) {
            const uint32_t safe = std::min(room, left);
            if (safe >= 8) {
                Pixel* const from = dst;
                const Pixel* const limit = dst + safe - 8;
                for (;;) {
                    const uint32_t byte = *p;
                    const Step& low = step_at(next, byte);
                    dst[0] = current_color + low.sums[0];
                    dst[1] = current_color + low.sums[1];
                    if (low.pixels > 2) {
                        dst[2] = current_color + low.sums[2];
                        dst[3] = current_color + low.sums[3];
                    }
                    dst += low.pixels;
                    current_color += low.total;
                    const Step& high = step_at(low.next, byte >> kStepBits);
                    dst[0] = current_color + high.sums[0];
                    dst[1] = current_color + high.sums[1];
                    if (high.pixels > 2) {
                        dst[2] = current_color + high.sums[2];
                        dst[3] = current_color + high.sums[3];
                    }
                    dst += high.pixels;
                    current_color += high.total;
                    next = high.next;
                    if (dst > limit || p + 1 == end) break;
                    p++;
                }
                const uint32_t pixels = dst - from;
                room -= pixels;
                left -= pixels;
                if (!left) break;
                if (p + 1 == end) break;
                continue;
            }
            uint32_t byte = *p;
            for (int half = 0; half < 2; half++, byte >>= kStepBits) {
                const Step& step = step_at(next, byte);
                const uint32_t pixels = std::min<uint32_t>(step.pixels, left);
                if (pixels <= room) {
                    for (uint32_t i = 0; i < pixels; i++) dst[i] = current_color + step.sums[i];
                    dst += pixels;
                    room -= pixels;
                } else {
                    out = reinterpret_cast<uint8_t*>(dst);
                    written = total - left;
                    for (uint32_t i = 0; i < pixels; i++) put(current_color + step.sums[i]);
                    dst = reinterpret_cast<Pixel*>(out);
                    room = out ? (out_end - out) / sizeof(Pixel) : 0;
                }
                left -= pixels;
                if (!left) break;
                current_color += step.total;
                next = step.next;
            }
            if (!left || p + 1 == end) break;
        }
        out = reinterpret_cast<uint8_t*>(dst);
        written = total - left;
        if (!left) {
            finish_write();
            return p;
        }
        table_state = next / (kStepValues * sizeof(Step));
        color = current_color;
        return p;
    }

    __attribute__((noinline)) const uint8_t* skip_bits(const uint8_t* p, const uint8_t* end) {
        const auto* step_bytes = reinterpret_cast<const uint8_t*>(active_steps);
        uint32_t next = table_state * (kStepValues * sizeof(Step));
        uint32_t left = total - written;
        for (;; p++) {
            uint32_t byte = *p;
            for (int half = 0; half < 2; half++, byte >>= kStepBits) {
                const auto& step = *reinterpret_cast<const Step*>(
                    step_bytes + next + (byte & (kStepValues - 1)) * sizeof(Step));
                if (step.pixels >= left) {
                    written = total;
                    state = State::Idle;
                    return p;
                }
                left -= step.pixels;
                next = step.next;
            }
            if (p + 1 == end) break;
        }
        written = total - left;
        table_state = next / (kStepValues * sizeof(Step));
        return p;
    }

    void begin_command() {
        const auto cmd = static_cast<displaylink::Command>(command);
        if (cmd == displaylink::Command::WriteRegister) {
            write_register(header[0], header[1]);
            state = State::Idle;
            return;
        }
        if (cmd == displaylink::Command::LoadTable) {
            load_table();
            return;
        }
        address = header[0] << 16 | header[1] << 8 | header[2];
        total = header[3] ? header[3] : 256;
        written = 0;
        pixel_half = false;
        pixel_bytes = command >= static_cast<uint8_t>(displaylink::Command::WriteRaw16) &&
                              command != static_cast<uint8_t>(displaylink::Command::WriteCompressed8)
                          ? 2
                          : 1;
        // A 16-bit pixel must not cross a graphics page boundary.
        if (pixel_bytes == 2) address &= ~1u;
        switch (cmd) {
            case displaylink::Command::WriteCopy8:
                state = State::Idle;
                return;
            case displaylink::Command::WriteCopy16: {
                const uint32_t source = header[4] << 16 | header[5] << 8 | header[6];
                const uint32_t bytes = total * pixel_bytes;
                invalidate(source, bytes);
                invalidate(address, bytes);
                wait_write_backs();
                vram.copy(address, source, bytes);
                if (uint8_t* target = vram.contiguous(address, bytes)) {
                    esp_cache_msync(target, bytes,
                                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
                }
                mark(address, bytes);
                state = State::Idle;
                return;
            }
            case displaylink::Command::WriteRaw8:
            case displaylink::Command::WriteRaw16:
                target();
                state = State::RawPixels;
                break;
            case displaylink::Command::WriteRl8:
            case displaylink::Command::WriteRl16:
                target();
                state = State::RunCount;
                break;
            case displaylink::Command::WriteCompressed8:
            case displaylink::Command::WriteCompressed16:
                if (!table_loaded) {
                    ESP_LOGW("displaylink", "compressed pixels without a table");
                    state = State::Idle;
                    return;
                }
                if (cmd == displaylink::Command::WriteCompressed16) {
                    active_steps = steps;
                    table_state = displaylink::kTableStart16;
                } else {
                    active_steps = steps8;
                    table_state = displaylink::kTableStart8;
                }
                color = 0;
                target();
                state = State::Bits;
                break;
            default:
                // WriteRlx8/WriteRlx16 and WriteCopy8
                target();
                state = State::SpanCount;
                break;
        }
    }

    void parse(const uint8_t* data, uint32_t length) {
        for (const uint8_t* p = data, *end = data + length; p < end; p++) {
            const uint8_t byte = *p;
            switch (state) {
                case State::Idle:
                    if (byte == displaylink::kCommandStart) state = State::Command;
                    break;
                case State::Command:
                    if (byte == displaylink::kCommandStart) break;
                    command = byte;
                    header_bytes = 0;
                    switch (static_cast<displaylink::Command>(byte)) {
                        case displaylink::Command::WriteRegister:
                            header_length = 2;
                            break;
                        case displaylink::Command::WriteRaw8:
                        case displaylink::Command::WriteRl8:
                        case displaylink::Command::WriteRlx8:
                        case displaylink::Command::WriteRaw16:
                        case displaylink::Command::WriteRl16:
                        case displaylink::Command::WriteRlx16:
                        case displaylink::Command::WriteCompressed8:
                        case displaylink::Command::WriteCompressed16:
                            header_length = 4;
                            break;
                        case displaylink::Command::WriteCopy8:
                        case displaylink::Command::WriteCopy16:
                            header_length = 7;
                            break;
                        case displaylink::Command::LoadTable:
                            header_length = 8;
                            break;
                        case displaylink::Command::Sync:
                            state = State::Idle;
                            continue;
                        default:
                            ESP_LOGW("displaylink", "unknown command 0x%02x", byte);
                            state = State::Idle;
                            continue;
                    }
                    state = State::Header;
                    break;
                case State::Header:
                    header[header_bytes++] = byte;
                    if (header_bytes == header_length) begin_command();
                    break;
                case State::RawPixels:
                    if (!pixel_byte(byte)) break;
                    put(pixel);
                    if (written == total) finish_write();
                    break;
                case State::RunCount:
                    count = byte ? byte : 256;
                    state = State::RunPixel;
                    break;
                case State::RunPixel:
                    if (!pixel_byte(byte)) break;
                    repeat(pixel, std::min(count, total - written));
                    if (written < total) state = State::RunCount;
                    else finish_write();
                    break;
                case State::SpanCount:
                    count = byte ? byte : 256;
                    state = State::SpanPixels;
                    break;
                case State::SpanPixels:
                    if (!pixel_byte(byte)) break;
                    put(pixel);
                    if (written == total) finish_write();
                    else if (!--count) state = State::RepeatCount;
                    break;
                case State::RepeatCount:
                    repeat(pixel, std::min<uint32_t>(byte, total - written));
                    if (written < total) state = State::SpanCount;
                    else finish_write();
                    break;
                case State::TableEntries:
                    header[header_bytes++] = byte;
                    if (header_bytes == displaylink::kTableEntryBytes) table_entry();
                    break;
                case State::Bits:
                    p = pixel_bytes == 2 ? bits(p, end) : skip_bits(p, end);
                    break;
            }
        }
    }

    static void receive_done(usb_device::Transfer* transfer) {
        auto* slot = static_cast<Slot*>(transfer->context);
        Impl* self = slot->owner;
        if (transfer->status == usb_device::TransferStatus::Canceled) {
            slot->busy = false;
            return;
        }
        if (transfer->status == usb_device::TransferStatus::Completed &&
            transfer->actual > 0) {
            // The USB stack invalidates the transfer buffer's cache before handing it over.
            if (self->worker_running.load() && self->queue != nullptr) {
                const Job job = {slot, std::min<uint32_t>(transfer->actual, Impl::kSlotBytes), false};
                if (xQueueSend(self->queue, &job, portMAX_DELAY) == pdTRUE) {
                    // The worker parses the buffer and re-submits the slot when it is free.
                    return;
                }
            }
        } else if (transfer->status != usb_device::TransferStatus::Completed) {
            ESP_LOGW("displaylink", "bulk status %d", static_cast<int>(transfer->status));
        }
        slot->busy = false;
        if (self->configured.load() && self->worker_running.load()) self->submit_slot(*slot);
    }

    bool control(const usb_device::ControlRequest& request, uint8_t* data, size_t* bytes) {
        if ((request.request_type & kRequestTypeMask) != kRequestTypeVendor) return false;
        const auto code = static_cast<displaylink::Request>(request.request);
        if (request.request_type & kDirectionIn) {
            const size_t length = std::min<size_t>(*bytes, request.length);
            switch (code) {
                case displaylink::Request::ReadEdid: {
                    if ((request.index & 0xff) != displaylink::kEdidIndex || !length) break;
                    const uint32_t offset = request.value >> 8 | (request.value & 0xff) << 8;
                    data[0] = 0;
                    for (size_t i = 1; i < length; i++) {
                        data[i] = offset + i - 1 < sizeof(edid) ? edid[offset + i - 1] : 0;
                    }
                    *bytes = length;
                    return true;
                }
                case displaylink::Request::ReadMemory:
                    for (size_t i = 0; i < length; i++) {
                        data[i] = memory[(request.index + i) % displaylink::kMemoryBytes];
                    }
                    *bytes = length;
                    return true;
                case displaylink::Request::ReadStatus:
                    *bytes = std::min(length, sizeof(displaylink::kStatus));
                    memcpy(data, &displaylink::kStatus, *bytes);
                    return true;
                default:
                    break;
            }
            ESP_LOGW("displaylink", "request 0x%02x in, value 0x%04x index 0x%04x length %u",
                     request.request, request.value, request.index, request.length);
            return false;
        }
        switch (code) {
            case displaylink::Request::WriteMemory:
                if (request.value) return true;
                for (size_t i = 0; i < *bytes; i++) {
                    memory[(request.index + i) % displaylink::kMemoryBytes] = data[i];
                }
                return true;
            case displaylink::Request::SetKey:
                if (*bytes != sizeof(displaylink::kNullKey) ||
                    memcmp(data, displaylink::kNullKey, *bytes)) {
                    ESP_LOGW("displaylink", "encryption is not supported");
                }
                return true;
            case displaylink::Request::EndTransfer:
                return true;
            default:
                break;
        }
        ESP_LOGW("displaylink", "request 0x%02x out, value 0x%04x index 0x%04x, %u bytes",
                 request.request, request.value, request.index, static_cast<unsigned>(*bytes));
        return false;
    }

    void configured_cb() {
        configured = true;
        streaming = false;
        report(true);
        for (Slot& slot : slots) {
            submit_slot(slot);
        }
        show_waiting(true);
    }

    void unconfigured_cb() {
        configured = false;
        streaming = false;
        report(true);
        restore_display_power();
        if (worker_running.load() && queue != nullptr) {
            const Job job = {nullptr, 0, true};
            xQueueSend(queue, &job, pdMS_TO_TICKS(10));
        } else {
            reset_all();
        }
        show_waiting(false);
    }

    bool start_resources() {
        const size_t tile_bytes = static_cast<size_t>(kTileWidth) * kTileRows * 2;
        for (int i = 0; i < kMaxTiles; i++) {
            uint8_t* pixels = static_cast<uint8_t*>(
                heap_caps_aligned_alloc(64, tile_bytes, MALLOC_CAP_SPIRAM));
            if (pixels == nullptr) {
                for (int j = 0; j < tile_buffer_count; j++) {
                    heap_caps_free(tile_buffers[j]);
                    tile_buffers[j] = nullptr;
                }
                tile_buffer_count = 0;
                return false;
            }
            tile_buffers[tile_buffer_count++] = pixels;
        }
        write_backs_done = xSemaphoreCreateCounting(kMaxWriteBacks, 0);
        if (!write_backs_done) return false;
        ppa_client_config_t config = {};
        config.oper_type = PPA_OPERATION_SRM;
        config.max_pending_trans_num = kMaxWriteBacks;
        if (ppa_register_client(&config, &copier) != ESP_OK) {
            copier = nullptr;
            return false;
        }
        ppa_event_callbacks_t callbacks = {};
        callbacks.on_trans_done = write_back_done_cb;
        if (ppa_client_register_event_callbacks(copier, &callbacks) != ESP_OK) {
            ppa_unregister_client(copier);
            copier = nullptr;
            return false;
        }
        setup_windows();
        return true;
    }

    void free_resources() {
        if (write_backs_done != nullptr) wait_write_backs();
        if (env.panel && env.panel_mutex) {
            std::lock_guard<std::mutex> lock(*env.panel_mutex);
            env.panel->monitor_wait_blits();
        }
        if (copier != nullptr) {
            ppa_unregister_client(copier);
            copier = nullptr;
        }
        if (write_backs_done != nullptr) {
            vSemaphoreDelete(write_backs_done);
            write_backs_done = nullptr;
        }
        write_backs_sent = write_backs_done_count = 0;
        for (int i = 0; i < tile_buffer_count; i++) {
            heap_caps_free(tile_buffers[i]);
            tile_buffers[i] = nullptr;
        }
        tile_buffer_count = 0;
        window_count = 0;
        for (Window& window : windows) window = {};
        for (Spare& spare : spares) spare = {};
        for (Slot& slot : slots) {
            heap_caps_free(slot.data);
            slot.data = nullptr;
        }
        heap_caps_free(memory);
        memory = nullptr;
        heap_caps_free(table);
        heap_caps_free(steps);
        heap_caps_free(steps8);
        table = nullptr;
        steps = nullptr;
        steps8 = nullptr;
        table_states = table_loaded = 0;
        vendor.reset();
    }
};

DisplayLinkMonitor::DisplayLinkMonitor(MonitorEnvironment env)
    : impl(std::make_unique<Impl>(std::move(env))) {}

DisplayLinkMonitor::~DisplayLinkMonitor() {
    stop();
}

esp_err_t DisplayLinkMonitor::start(usb_device::Device& device) {
    Impl& s = *impl;
    s.memory = static_cast<uint8_t*>(heap_caps_calloc(1, displaylink::kMemoryBytes, MALLOC_CAP_SPIRAM));
    if (!s.memory) return ESP_ERR_NO_MEM;
    for (Impl::Slot& slot : s.slots) {
        slot.owner = &s;
        slot.data = static_cast<uint8_t*>(
            heap_caps_aligned_alloc(kBufferAlignment, Impl::kSlotBytes, MALLOC_CAP_SPIRAM));
        if (!slot.data) return ESP_ERR_NO_MEM;
        slot.transfer.buffer = slot.data;
        slot.transfer.length = Impl::kSlotBytes;
        slot.transfer.callback = Impl::receive_done;
        slot.transfer.context = &slot;
    }
    if (!s.start_resources()) {
        s.free_resources();
        return ESP_ERR_NO_MEM;
    }
    if (!s.presenter.start()) {
        s.free_resources();
        return ESP_ERR_NO_MEM;
    }
    if (!s.start_worker()) {
        s.presenter.stop();
        s.free_resources();
        return ESP_ERR_NO_MEM;
    }

    usb_device::Vendor::Config config;
    config.name = "Tab5 Display";
    config.in = false;
    config.out = true;
    config.configured = [&s] { s.configured_cb(); };
    config.unconfigured = [&s] { s.unconfigured_cb(); };
    config.control = [&s](const usb_device::ControlRequest& request, uint8_t* data, size_t* bytes) {
        return s.control(request, data, bytes);
    };
    s.vendor = std::make_shared<usb_device::Vendor>(std::move(config));
    return device.add(s.vendor);
}

void DisplayLinkMonitor::stop() {
    if (!impl) return;
    impl->stop_worker();
    impl->presenter.stop();
    impl->free_resources();
}

bool DisplayLinkMonitor::streaming() const {
    return impl && impl->streaming.load();
}

void DisplayLinkMonitor::mark_dirty() {
    if (impl) impl->presenter.mark_dirty();
}

// ---------------------------------------------------------------------------
// Generic USB Display (GUD)
// ---------------------------------------------------------------------------

struct GudMonitor::Impl {
    static constexpr uint32_t kHighSpeedPacketBytes = 512;
    static constexpr uint32_t kMaxTransferBytes = 16 * 65024;
    static constexpr int kSlots = 2;

    struct Slot {
        usb_device::Transfer transfer = {};
        Impl* owner = nullptr;
        gud::SetBuffer buffer = {};
        bool busy = false;
        uint8_t* data = nullptr;
    };

    MonitorEnvironment env;
    MonitorPresenter presenter;
    usb_device::Device* device = nullptr;
    std::shared_ptr<usb_device::Vendor> vendor;
    Slot slots[kSlots] = {};
    std::atomic<bool> configured{false};
    std::atomic<bool> streaming{false};
    bool reported_configured = false;
    bool reported_streaming = false;
    bool enabled = false;
    int width = 0;
    int height = 0;
    uint32_t buffer_bytes = 0;
    gud::Status status = gud::Status::Ok;
    bool changed = false;
    int brightness = 80;
    int checked_brightness = 80;
    gud::SetBuffer checked_buffer = {};
    uint32_t checked_hash = 0;

    Impl(MonitorEnvironment environment) : env(std::move(environment)) {
        presenter.env = &env;
    }

    void report(bool force = false) {
        const bool c = configured.load();
        const bool s = streaming.load();
        if (!force && c == reported_configured && s == reported_streaming) return;
        reported_configured = c;
        reported_streaming = s;
        if (env.status_changed) env.status_changed(c, s);
    }

    void show_waiting(bool connected) {
        if (env.panel && env.panel_mutex) {
            std::lock_guard<std::mutex> lock(*env.panel_mutex);
            env.panel->monitor_show_waiting(connected);
        }
        presenter.mark_dirty();
    }

    uint32_t packet_bytes() const {
        return device && device->speed() == usb_device::Speed::High
                   ? kHighSpeedPacketBytes
                   : 64;
    }

    static gud::DisplayMode display_mode() {
        gud::DisplayMode mode = {};
        mode.hdisplay = kLogicalWidth;
        mode.hsync_start = kLogicalWidth + 8;
        mode.hsync_end = kLogicalWidth + 40;
        mode.htotal = kLogicalWidth + 80;
        mode.vdisplay = kLogicalHeight;
        mode.vsync_start = kLogicalHeight + 3;
        mode.vsync_end = kLogicalHeight + 8;
        mode.vtotal = kLogicalHeight + 20;
        mode.clock = mode.htotal * mode.vtotal * 60 / 1000;
        mode.flags = gud::kModeFlagPreferred;
        return mode;
    }

    template <typename T>
    static bool reply(const T& value, uint8_t* data, size_t* bytes) {
        if (*bytes < sizeof(value)) return false;
        memcpy(data, &value, sizeof(value));
        *bytes = sizeof(value);
        return true;
    }

    bool get(gud::Request request, uint16_t value, uint8_t* data, size_t* bytes) {
        switch (request) {
            case gud::Request::GetDescriptor: {
                gud::DisplayDescriptor descriptor = {};
                descriptor.magic = gud::kMagic;
                descriptor.version = gud::kVersion;
                descriptor.compression = 0;
                descriptor.max_buffer_size = buffer_bytes;
                descriptor.min_width = 720;
                descriptor.max_width = 1280;
                descriptor.min_height = 720;
                descriptor.max_height = 1280;
                return reply(descriptor, data, bytes);
            }
            case gud::Request::GetFormats:
                return reply(gud::kPixelFormatRgb565, data, bytes);
            case gud::Request::GetProperties:
                *bytes = 0;
                return true;
            case gud::Request::GetConnectors:
                return reply(gud::ConnectorDescriptor{gud::kConnectorTypePanel,
                                                      gud::kConnectorFlagPollStatus},
                             data, bytes);
            default:
                break;
        }
        if (value != 0) {
            status = gud::Status::InvalidParameter;
            return false;
        }
        switch (request) {
            case gud::Request::GetConnectorProperties:
                return reply(gud::Property{gud::kPropertyBacklightBrightness,
                                           static_cast<uint64_t>(brightness)},
                             data, bytes);
            case gud::Request::GetConnectorStatus: {
                const bool ok = reply<uint8_t>(
                    gud::kConnectorStatusConnected |
                        (changed ? gud::kConnectorStatusChanged : 0),
                    data, bytes);
                if (ok) changed = false;
                return ok;
            }
            case gud::Request::GetConnectorModes:
                return reply(display_mode(), data, bytes);
            case gud::Request::GetConnectorEdid:
                *bytes = 0;
                return true;
            default:
                return false;
        }
    }

    bool check_state(const uint8_t* data, size_t bytes) {
        gud::State state = {};
        if (bytes < sizeof(state) || (bytes - sizeof(state)) % sizeof(gud::Property)) {
            status = gud::Status::ProtocolError;
            return false;
        }
        memcpy(&state, data, sizeof(state));
        if (state.mode.hdisplay != kLogicalWidth || state.mode.vdisplay != kLogicalHeight ||
            state.format != gud::kPixelFormatRgb565 || state.connector != 0) {
            ESP_LOGW("gud", "state %ux%u format 0x%02x connector %u rejected",
                     static_cast<unsigned>(state.mode.hdisplay),
                     static_cast<unsigned>(state.mode.vdisplay), state.format, state.connector);
            status = gud::Status::InvalidParameter;
            return false;
        }
        int next_brightness = brightness;
        for (size_t offset = sizeof(state); offset < bytes; offset += sizeof(gud::Property)) {
            gud::Property property = {};
            memcpy(&property, data + offset, sizeof(property));
            if (property.prop == gud::kPropertyBacklightBrightness) {
                next_brightness = static_cast<int>(std::min<uint64_t>(property.val, 100));
            }
        }
        checked_brightness = next_brightness;
        checked_hash = state.mode.hdisplay << 16 | state.mode.vdisplay;
        return true;
    }

    bool set_buffer(const uint8_t* data, size_t bytes) {
        gud::SetBuffer buffer = {};
        if (bytes != sizeof(buffer)) {
            status = gud::Status::ProtocolError;
            return false;
        }
        memcpy(&buffer, data, sizeof(buffer));
        if (buffer.compression != 0 || !buffer.width || !buffer.height ||
            buffer.x + buffer.width > kLogicalWidth ||
            buffer.y + buffer.height > kLogicalHeight ||
            buffer.length != buffer.width * buffer.height * 2 || !buffer.length ||
            buffer.length > buffer_bytes || !enabled || width == 0) {
            ESP_LOGW("gud", "buffer %ux%u at %u,%u, %u bytes, compression %u rejected",
                     static_cast<unsigned>(buffer.width), static_cast<unsigned>(buffer.height),
                     static_cast<unsigned>(buffer.x), static_cast<unsigned>(buffer.y),
                     static_cast<unsigned>(buffer.length), buffer.compression);
            status = gud::Status::InvalidParameter;
            return false;
        }
        Slot* slot = nullptr;
        for (Slot& candidate : slots) {
            if (!candidate.busy) {
                slot = &candidate;
                break;
            }
        }
        if (slot == nullptr) {
            status = gud::Status::Busy;
            return false;
        }
        const uint32_t packet = packet_bytes();
        slot->busy = true;
        slot->buffer = buffer;
        slot->transfer.buffer = slot->data;
        slot->transfer.length = (buffer.length + packet - 1) / packet * packet;
        const esp_err_t err = vendor->out().submit(&slot->transfer);
        if (err != ESP_OK) {
            slot->busy = false;
            ESP_LOGE("gud", "submit: %s", esp_err_to_name(err));
            status = gud::Status::Error;
            return false;
        }
        return true;
    }

    bool set(gud::Request request, uint16_t value, const uint8_t* data, size_t bytes) {
        switch (request) {
            case gud::Request::SetConnectorForceDetect:
                return true;
            case gud::Request::SetBuffer:
                return set_buffer(data, bytes);
            case gud::Request::SetStateCheck:
                return check_state(data, bytes);
            case gud::Request::SetStateCommit:
                width = static_cast<int>(checked_hash >> 16);
                height = static_cast<int>(checked_hash & 0xffff);
                if (width == kLogicalWidth && height == kLogicalHeight) {
                    if (enabled && !streaming.exchange(true)) {
                        if (env.panel && env.panel_mutex) {
                            std::lock_guard<std::mutex> lock(*env.panel_mutex);
                            env.panel->monitor_stream_begin();
                        }
                        report();
                    }
                }
                if (checked_brightness != brightness) {
                    brightness = checked_brightness;
                    if (env.set_brightness) env.set_brightness(brightness);
                }
                return true;
            case gud::Request::SetControllerEnable:
                if (bytes != 1) break;
                enabled = data[0] != 0;
                if (enabled) {
                    if (width == kLogicalWidth && height == kLogicalHeight &&
                        !streaming.exchange(true)) {
                        if (env.panel && env.panel_mutex) {
                            std::lock_guard<std::mutex> lock(*env.panel_mutex);
                            env.panel->monitor_stream_begin();
                        }
                        report();
                    }
                } else if (streaming.exchange(false)) {
                    report();
                    show_waiting(configured.load());
                }
                return true;
            case gud::Request::SetDisplayEnable:
                if (bytes != 1) break;
                if (env.display_power) env.display_power(data[0] != 0);
                return true;
            default:
                return false;
        }
        status = gud::Status::ProtocolError;
        return false;
    }

    bool control(const usb_device::ControlRequest& request, uint8_t* data, size_t* bytes) {
        if ((request.request_type & kRequestTypeMask) != kRequestTypeVendor) return false;
        const auto code = static_cast<gud::Request>(request.request);
        if (code == gud::Request::GetStatus) {
            if (*bytes < 1) return false;
            data[0] = static_cast<uint8_t>(status);
            *bytes = 1;
            return true;
        }
        status = gud::Status::Ok;
        const bool ok = request.request_type & kDirectionIn
                            ? get(code, request.value, data, bytes)
                            : set(code, request.value, data, *bytes);
        if (!ok && status == gud::Status::Ok) status = gud::Status::RequestNotSupported;
        if (!ok) ESP_LOGW("gud", "request 0x%02x: status %d", request.request,
                         static_cast<int>(status));
        return ok;
    }

    static void receive_done(usb_device::Transfer* transfer) {
        auto* slot = static_cast<Slot*>(transfer->context);
        Impl* self = slot->owner;
        if (transfer->status == usb_device::TransferStatus::Completed &&
            transfer->actual == slot->buffer.length) {
            // The transfer length is padded to the high-speed packet size (a multiple of 512),
            // and the slot buffer is 128-byte aligned, so M2C invalidate meets cache-line rules.
            esp_cache_msync(transfer->buffer, slot->transfer.length, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
            {
                std::lock_guard<std::mutex> lock(*self->env.panel_mutex);
                self->env.panel->monitor_blit_rect(static_cast<int>(slot->buffer.x),
                                                   static_cast<int>(slot->buffer.y),
                                                   static_cast<int>(slot->buffer.width),
                                                   static_cast<int>(slot->buffer.height),
                                                   transfer->buffer);
            }
            self->presenter.mark_dirty();
        } else if (transfer->status != usb_device::TransferStatus::Canceled) {
            ESP_LOGW("gud", "bulk status %d, %u of %u bytes",
                     static_cast<int>(transfer->status), static_cast<unsigned>(transfer->actual),
                     static_cast<unsigned>(slot->buffer.length));
        }
        slot->busy = false;
    }

    void configured_cb() {
        configured = true;
        streaming = false;
        changed = true;
        report(true);
        show_waiting(true);
    }

    void unconfigured_cb() {
        configured = false;
        streaming = false;
        enabled = false;
        width = height = 0;
        report(true);
        if (env.display_power) env.display_power(true);
        show_waiting(false);
    }

    void free_resources() {
        for (Slot& slot : slots) {
            heap_caps_free(slot.data);
            slot.data = nullptr;
        }
        vendor.reset();
    }
};

GudMonitor::GudMonitor(MonitorEnvironment env) : impl(std::make_unique<Impl>(std::move(env))) {}

GudMonitor::~GudMonitor() {
    stop();
}

esp_err_t GudMonitor::start(usb_device::Device& device) {
    Impl& s = *impl;
    s.device = &device;
    s.buffer_bytes = std::min<uint32_t>(kLogicalWidth * kLogicalHeight * 2, Impl::kMaxTransferBytes);
    const uint32_t slot_bytes = (s.buffer_bytes + 511) / 512 * 512;
    for (Impl::Slot& slot : s.slots) {
        slot.owner = &s;
        slot.data = static_cast<uint8_t*>(
            heap_caps_aligned_alloc(kBufferAlignment, slot_bytes, MALLOC_CAP_SPIRAM));
        if (!slot.data) return ESP_ERR_NO_MEM;
        slot.transfer.callback = Impl::receive_done;
        slot.transfer.context = &slot;
    }
    if (!s.presenter.start()) return ESP_ERR_NO_MEM;

    usb_device::Vendor::Config config;
    config.name = "Tab5 Display";
    config.in = false;
    config.out = true;
    config.configured = [&s] { s.configured_cb(); };
    config.unconfigured = [&s] { s.unconfigured_cb(); };
    config.control = [&s](const usb_device::ControlRequest& request, uint8_t* data, size_t* bytes) {
        return s.control(request, data, bytes);
    };
    s.vendor = std::make_shared<usb_device::Vendor>(std::move(config));
    return device.add(s.vendor);
}

void GudMonitor::stop() {
    if (!impl) return;
    impl->presenter.stop();
    impl->free_resources();
}

bool GudMonitor::streaming() const {
    return impl && impl->streaming.load();
}

void GudMonitor::mark_dirty() {
    if (impl) impl->presenter.mark_dirty();
}
