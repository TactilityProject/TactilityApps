#include "ZoomFonts.h"

#include <binfont/binfont.h>
#include <binfont/generator.h>
#include <lvgl/binfont.h>
#include <lvgl/fonts.h>
#include <lvgl/lvgl.h>
#include <tactility/concurrent/thread.h>
#include <tactility/log.h>
#include <tactility/memory.h>

namespace {

constexpr auto* TAG = "browser";
// Smaller text can't be read at all
constexpr int MIN_SIZE = 6;
// The rasterizer keeps its work areas on the stack
#ifdef ESP_PLATFORM
constexpr size_t STACK_SIZE = 12 * 1024;
#else
constexpr size_t STACK_SIZE = 64 * 1024;
#endif

struct Job {
    const char* path;
    uint16_t size;
    uint8_t bpp;
    uint8_t* data = nullptr;
    size_t length = 0;
};

int32_t generate(void* context) {
    auto* job = static_cast<Job*>(context);
    BinFontGeneratorConfig config {};
    config.ttf_path = job->path;
    config.size = job->size;
    config.bpp = job->bpp;
    if (binfont_generate(&config, &job->data, &job->length) != ERROR_NONE) job->data = nullptr;
    return 0;
}

}

void ZoomFonts::clear() {
    lvgl_lock();
    for (Font* font : { &body, &heading }) {
        if (font->font != nullptr) lvgl_binfont_destroy(font->font);
        if (font->data != nullptr) binfont_close(font->data);
        *font = {};
    }
    lvgl_unlock();
}

void ZoomFonts::load(const std::string& ttfPath, int percent) {
    clear();
    if (percent == 100 || ttfPath.empty()) return;

    const int base = static_cast<int>(lvgl_get_text_font_height(FONT_SIZE_DEFAULT));
    const int bodySize = base * percent / 100;
    // Headings are a quarter larger, as the system's large font is
    const int headingSize = base * percent * 5 / 400;

    auto create = [&ttfPath](Font& target, int size, LvglFontSize system) {
        Job job { ttfPath.c_str(), static_cast<uint16_t>(size < MIN_SIZE ? MIN_SIZE : size),
            static_cast<uint8_t>(memory_external_total() > 0 ? 4 : 2) };
        Thread* thread = thread_alloc_full("browser_font", STACK_SIZE, generate, &job, tskNO_AFFINITY);
        if (thread == nullptr) return;
        if (thread_start(thread) == ERROR_NONE) thread_join(thread, portMAX_DELAY, pdMS_TO_TICKS(10));
        thread_free(thread);
        if (job.data == nullptr) {
            LOG_W(TAG, "Failed to generate a %d px font", size);
            return;
        }
        // Takes over the data, also when it fails
        if (binfont_open_memory(job.data, job.length, true, &target.data) != ERROR_NONE) {
            target.data = nullptr;
            return;
        }
        target.font = lvgl_binfont_create(target.data);
        // For characters that the file lacks
        if (target.font != nullptr) target.font->fallback = lvgl_get_text_font(system);
    };
    create(body, bodySize, FONT_SIZE_DEFAULT);
    create(heading, headingSize, FONT_SIZE_LARGE);
}
