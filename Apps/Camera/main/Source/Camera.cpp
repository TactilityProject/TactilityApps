// SPDX-License-Identifier: GPL-3.0-or-later
#include <AppLocalisation.h>

#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <lvgl/fonts.h>
#include <lvgl/lvgl.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/window_manager.h>

#include <sys/stat.h>
#include <unistd.h>

#include <tactility/check.h>
#include <tactility/concurrent/thread.h>
#include <tactility/device.h>
#include <tactility/drivers/camera.h>
#include <tactility/freertos/semphr.h>
#include <tactility/log.h>
#include <tactility/memory.h>

namespace {

constexpr uint32_t FRAME_TIMEOUT_MS = 200;

struct Context {
    uint32_t appInstanceId;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t windowBit = 0;

    CameraHandle camHandle = nullptr;

    uint8_t* displayBuf[2] = {};
    int displayBufIdx = 0;
    int publishedDisplayBufIdx = -1;
    uint32_t frameWidth = 0;
    uint32_t frameHeight = 0;

    Thread* camThread = nullptr;
    SemaphoreHandle_t camHandleMutex = nullptr;

    std::atomic<bool> captureNext {false};
    bool hasCamera = false;
    bool hasFlash = false;
    std::atomic<bool> flashOn {false};
    bool appliedFlashOn = false;
    std::atomic<bool> stopping {false};

    std::atomic<lv_display_rotation_t> displayRotation {LV_DISPLAY_ROTATION_0};

    // Widgets, guarded by the LVGL lock and null while the window isn't visible
    lv_obj_t* captureButton = nullptr;
    lv_obj_t* previewContainer = nullptr;
    lv_obj_t* previewCanvas = nullptr;
    lv_obj_t* toastLabel = nullptr;
    lv_timer_t* toastTimer = nullptr;
};

static void anim_opa_cb(void* var, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t*)var, v, 0);
    lv_obj_set_hidden((lv_obj_t*)var, v == LV_OPA_TRANSP);
}

static void toastTimerCb(lv_timer_t *timer) {
    auto* ctx = static_cast<Context*>(lv_timer_get_user_data(timer));
    lv_timer_delete(timer);
    if (ctx != nullptr) {
        ctx->toastTimer = nullptr;
        if (ctx->toastLabel != nullptr) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, ctx->toastLabel);
            lv_anim_set_values(&a, LV_OPA_90, LV_OPA_TRANSP);
            lv_anim_set_time(&a, 300);
            lv_anim_set_exec_cb(&a, anim_opa_cb);
            lv_anim_start(&a);
        }
    }
}

static void showToast(Context* ctx, const char *text) {
    if (!lvgl_try_lock(pdMS_TO_TICKS(100))) return;
    if (ctx->toastLabel == nullptr) {
        lvgl_unlock();
        return;
    }

    lv_anim_delete(ctx->toastLabel, anim_opa_cb);

    lv_label_set_text(ctx->toastLabel, text);
    lv_obj_set_hidden(ctx->toastLabel, false);
    lv_obj_move_foreground(ctx->toastLabel);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ctx->toastLabel);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_90);
    lv_anim_set_time(&a, 250);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

    if (ctx->toastTimer != nullptr) {
        lv_timer_del(ctx->toastTimer);
    }
    ctx->toastTimer = lv_timer_create(toastTimerCb, 3000, ctx);
    lvgl_unlock();
}

void buildTimestampedPath(const char* suffix, char* out, size_t outLen) {
    char dir[200];
    if (app_paths_get_user_data_directory("tactility.camera", dir, sizeof(dir)) != ERROR_NONE) {
        LOG_E("Camera", "Failed to resolve user data directory");
        out[0] = '\0';
        return;
    }
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        LOG_E("Camera", "mkdir failed for %s: errno=%d", dir, errno);
    }

    time_t now = time(nullptr);
    struct tm tm_info;
    localtime_r(&now, &tm_info);

    static uint32_t sequence = 0;
    char fname[64];
    strftime(fname, sizeof(fname), "/%Y%m%d_%H%M%S", &tm_info);
    const int written = snprintf(out, outLen, "%s%s_%04u%s", dir, fname, static_cast<unsigned>(sequence++), suffix);
    if (written < 0 || static_cast<size_t>(written) >= outLen) {
        LOG_E("Camera", "Path is too long");
        out[0] = '\0';
    }
}

bool saveJpeg(Context* ctx) {
    if (!ctx->camHandle) {
        showToast(ctx, tr("Capture failed: driver unavailable"));
        return false;
    }

    char path[256];
    buildTimestampedPath(".jpg", path, sizeof(path));

    uint8_t* jpegBuf = nullptr;
    size_t   jpegLen = 0;
    if (camera_capture_jpeg(ctx->camHandle, &jpegBuf, &jpegLen, 100) != ERROR_NONE || !jpegBuf) {
        showToast(ctx, tr("Capture failed: encode error"));
        return false;
    }

    bool ok = false;
    {
        FILE* f = fopen(path, "wbx");
        if (f) {
            const size_t written = fwrite(jpegBuf, 1, jpegLen, f);
            const int closeResult = fclose(f);
            ok = written == jpegLen && closeResult == 0;
            if (!ok) {
                unlink(path);
            }
        } else {
            LOG_E("Camera", "fopen failed for %s: errno=%d", path, errno);
        }
    }
    memory_free(jpegBuf);

    if (ok) {
        LOG_I("Camera", "Saved JPEG: %s (%zu bytes)", path, jpegLen);
        const char* basename = strrchr(path, '/');
        char msg[128];
        snprintf(msg, sizeof(msg), tr("Saved: %s"), basename ? basename + 1 : path);
        showToast(ctx, msg);
    } else {
        showToast(ctx, tr("Capture failed: cannot write file"));
    }
    return ok;
}

static void syncRotation(Context* ctx) {
    xSemaphoreTake(ctx->camHandleMutex, portMAX_DELAY);

    if (!ctx->camHandle) {
        xSemaphoreGive(ctx->camHandleMutex);
        return;
    }

    CameraRotation rot;
    switch (ctx->displayRotation.load()) {
        case LV_DISPLAY_ROTATION_90:  rot = CAMERA_ROTATION_90;  break;
        case LV_DISPLAY_ROTATION_180: rot = CAMERA_ROTATION_180; break;
        case LV_DISPLAY_ROTATION_270: rot = CAMERA_ROTATION_270; break;
        default:                      rot = CAMERA_ROTATION_0;   break;
    }
    camera_set_rotation(ctx->camHandle, rot);

    ctx->frameWidth  = camera_get_width(ctx->camHandle);
    ctx->frameHeight = camera_get_height(ctx->camHandle);

    xSemaphoreGive(ctx->camHandleMutex);
}

void onDisplayRotation(lv_event_t* e) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    if (!ctx) return;
    // Called on LVGL task - safe to read display rotation here
    lv_display_t* disp = static_cast<lv_display_t*>(lv_event_get_target(e));
    if (disp) ctx->displayRotation.store(lv_display_get_rotation(disp));
    syncRotation(ctx);
}

void onCaptureBtn(lv_event_t* e) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    if (ctx) {
        ctx->captureNext.store(true);
        showToast(ctx, tr("Capturing..."));
    }
}

void onFlashSwitch(lv_event_t* e) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    auto* flashSwitch = static_cast<lv_obj_t*>(lv_event_get_target(e));
    ctx->flashOn.store(lv_obj_has_state(flashSwitch, LV_STATE_CHECKED));
}

// Runs on the camera thread
static void applyFlash(Context* ctx, CameraHandle handle) {
    const bool flashOn = ctx->flashOn.load();
    if (flashOn == ctx->appliedFlashOn) return;
    ctx->appliedFlashOn = flashOn;
    if (camera_set_flash(handle, flashOn) != ERROR_NONE) {
        LOG_E("Camera", "Failed to set the flash");
        showToast(ctx, tr("Flash unavailable"));
    }
}

/** Replaces the preview, so LVGL stops using its buffer */
static void showCameraFailed(Context* ctx) {
    lvgl_lock();
    if (ctx->previewCanvas != nullptr) {
        lv_obj_delete(ctx->previewCanvas);
        ctx->previewCanvas = nullptr;
        auto* label = lv_label_create(ctx->previewContainer);
        lv_label_set_text(label, tr("Camera unavailable"));
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_obj_center(label);
        lv_obj_set_state(ctx->captureButton, LV_STATE_DISABLED, true);
    }
    lvgl_unlock();
}

int32_t cameraThreadMain(void* arg) {
    auto* ctx = static_cast<Context*>(arg);

    Device* camDev = nullptr;
    if (device_get_first_active_by_type(&CAMERA_TYPE, &camDev) != ERROR_NONE) {
        LOG_E("Camera", "Camera device not found");
        showCameraFailed(ctx);
        return 0;
    }

    CameraHandle handle = nullptr;
    if (camera_open(camDev, &handle) != ERROR_NONE) {
        LOG_E("Camera", "camera_open failed");
        device_put(camDev);
        showCameraFailed(ctx);
        return 0;
    }
    device_put(camDev);

    ctx->appliedFlashOn = false;
    xSemaphoreTake(ctx->camHandleMutex, portMAX_DELAY);
    ctx->camHandle = handle;
    xSemaphoreGive(ctx->camHandleMutex);
    syncRotation(ctx);
    showToast(ctx, tr("Camera Started..."));

    size_t frameSz = (size_t)camera_get_width(handle) * camera_get_height(handle) * 2;
    for (int i = 0; i < 2; i++) {
        const MemoryPolicy policy { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 0 };
        ctx->displayBuf[i] = static_cast<uint8_t*>(memory_alloc_with_policy(frameSz, &policy));
        if (!ctx->displayBuf[i]) {
            LOG_E("Camera", "Failed to alloc display buffer %d", i);
            xSemaphoreTake(ctx->camHandleMutex, portMAX_DELAY);
            camera_close(handle);
            ctx->camHandle = nullptr;
            xSemaphoreGive(ctx->camHandleMutex);
            for (int j = 0; j < 2; j++) {
                memory_free(ctx->displayBuf[j]);
                ctx->displayBuf[j] = nullptr;
            }
            showCameraFailed(ctx);
            return 0;
        }
    }

    uint8_t* frameBuf = nullptr;
    size_t frameLen = 0;

    while (!ctx->stopping.load()) {
        if (ctx->hasFlash) {
            applyFlash(ctx, handle);
        }

        if (ctx->captureNext.load()) {
            ctx->captureNext.store(false);
            saveJpeg(ctx);
            continue;
        }

        uint32_t frameWidth = 0;
        uint32_t frameHeight = 0;
        error_t err = camera_get_frame(handle, &frameBuf, &frameLen, FRAME_TIMEOUT_MS, &frameWidth, &frameHeight);
        if (err == ERROR_TIMEOUT) continue;
        if (err != ERROR_NONE) {
            LOG_E("Camera", "get_frame error: %d", (int)err);
            showCameraFailed(ctx);
            break;
        }

        int idx = ctx->publishedDisplayBufIdx < 0 ? 0 : ctx->publishedDisplayBufIdx ^ 1;
        if (frameLen > frameSz || (size_t)frameWidth * frameHeight * 2 > frameSz) {
            LOG_E("Camera", "Frame too large: %zu bytes (%ux%u)", frameLen, (unsigned)frameWidth, (unsigned)frameHeight);
            camera_release_frame(handle);
            continue;
        }
        memcpy(ctx->displayBuf[idx], frameBuf, frameLen);
        camera_release_frame(handle);
        ctx->displayBufIdx = idx;

        if (lvgl_try_lock(pdMS_TO_TICKS(50))) {
            lv_obj_t* previewCanvas = ctx->previewCanvas;
            const bool stopping = ctx->stopping.load();
            auto w = static_cast<int32_t>(frameWidth);
            auto h = static_cast<int32_t>(frameHeight);
            if (previewCanvas != nullptr && !stopping) {
                lv_canvas_set_buffer(previewCanvas, ctx->displayBuf[idx], w, h, LV_COLOR_FORMAT_RGB565);
                ctx->publishedDisplayBufIdx = idx;
            }
            lvgl_unlock();
        }
    }

    xSemaphoreTake(ctx->camHandleMutex, portMAX_DELAY);
    camera_close(handle);
    ctx->camHandle = nullptr;
    xSemaphoreGive(ctx->camHandleMutex);

    for (int i = 0; i < 2; i++) {
        memory_free(ctx->displayBuf[i]);
        ctx->displayBuf[i] = nullptr;
    }

    return 0;
}

void startCamera(Context* ctx) {
    // The thread writes files, so its stack stays in internal RAM
    ctx->camThread = thread_alloc_full("cam", 8 * 1024, cameraThreadMain, ctx, 0);
    check(ctx->camThread != nullptr);
    thread_set_priority(ctx->camThread, THREAD_PRIORITY_HIGH);
    if (thread_start(ctx->camThread) != ERROR_NONE) {
        LOG_E("Camera", "Failed to start the camera thread");
        showCameraFailed(ctx);
    }
}

void stopCamera(Context* ctx) {
    if (ctx->camThread == nullptr) return;

    thread_join(ctx->camThread, portMAX_DELAY, pdMS_TO_TICKS(20));
    thread_free(ctx->camThread);
    ctx->camThread = nullptr;
}

/** Runs the camera while the window is visible. Runs on the app task, because stopping waits for files that are written. */
void updateCamera(Context* ctx) {
    if (ctx->stopping.load()) stopCamera(ctx);

    lvgl_lock();
    const bool visible = ctx->previewContainer != nullptr;
    // The window can be hidden and shown again before the camera stopped
    const bool stopped = ctx->camThread == nullptr;
    if (stopped) ctx->stopping.store(!visible);
    lvgl_unlock();

    if (visible && stopped) startCamera(ctx);
}

void createWidgets(lv_obj_t* parent, Context* ctx) {
    lv_obj_set_scrollable(parent, false);
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(parent, 0, LV_STATE_DEFAULT);

    auto* toolbar = window_manager_toolbar_create(parent, ctx->appInstanceId, tr("Camera"));

    if (!ctx->hasCamera) {
        auto* wrapper = lv_obj_create(parent);
        lv_obj_set_width(wrapper, LV_PCT(100));
        lv_obj_set_flex_grow(wrapper, 1);
        lv_obj_set_style_border_width(wrapper, 0, LV_STATE_DEFAULT);
        auto* label = lv_label_create(wrapper);
        lv_label_set_text(label, tr("No camera found"));
        lv_obj_center(label);
        return;
    }

    ctx->captureButton = lvgl_toolbar_add_text_button_action(toolbar, LV_SYMBOL_EYE_OPEN, onCaptureBtn, ctx);
    if (ctx->hasFlash) {
        auto* flashSwitch = lvgl_toolbar_add_switch_action(toolbar);
        lv_obj_set_state(flashSwitch, LV_STATE_CHECKED, ctx->flashOn.load());
        lv_obj_add_event_cb(flashSwitch, onFlashSwitch, LV_EVENT_VALUE_CHANGED, ctx);
    }

    auto* main_wrapper = lv_obj_create(parent);
    lv_obj_set_flex_flow(main_wrapper, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(main_wrapper, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_flex_grow(main_wrapper, 1);
    lv_obj_set_width(main_wrapper, LV_PCT(100));
    lv_obj_set_height(main_wrapper, LV_PCT(100));
    lv_obj_set_style_pad_all(main_wrapper, 6, 0);
    lv_obj_set_style_border_width(main_wrapper, 0, 0);
    lv_obj_set_scrollable(main_wrapper, false);

    ctx->previewContainer = lv_obj_create(main_wrapper);
    lv_obj_set_size(ctx->previewContainer, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(ctx->previewContainer, lv_color_black(), 0);
    lv_obj_set_style_border_width(ctx->previewContainer, 0, 0);
    lv_obj_set_style_pad_all(ctx->previewContainer, 0, 0);
    lv_obj_set_style_radius(ctx->previewContainer, 0, 0);
    lv_obj_set_scrollable(ctx->previewContainer, false);

    ctx->previewCanvas = lv_canvas_create(ctx->previewContainer);
    lv_obj_set_style_bg_color(ctx->previewCanvas, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ctx->previewCanvas, LV_OPA_COVER, 0);
    lv_obj_center(ctx->previewCanvas);

    ctx->toastLabel = lv_label_create(lv_layer_top());
    lv_obj_align(ctx->toastLabel, LV_ALIGN_TOP_MID, 0, 52 * 2 + 24);
    lv_obj_set_style_radius(ctx->toastLabel, 16, 0);
    lv_obj_set_style_pad_hor(ctx->toastLabel, 24, 0);
    lv_obj_set_style_pad_ver(ctx->toastLabel, 12, 0);
    lv_obj_set_style_border_width(ctx->toastLabel, 2, 0);
    lv_obj_set_style_text_font(ctx->toastLabel, lvgl_get_text_font(FONT_SIZE_DEFAULT), 0);
    lv_obj_set_style_bg_opa(ctx->toastLabel, LV_OPA_90, 0);
    lv_obj_set_style_bg_color(ctx->toastLabel, lv_color_hex(0x181825), 0);
    lv_obj_set_style_text_color(ctx->toastLabel, lv_color_white(), 0);
    lv_obj_set_style_border_color(ctx->toastLabel, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_shadow_width(ctx->toastLabel, 16, 0);
    lv_obj_set_style_shadow_color(ctx->toastLabel, lv_color_black(), 0);
    lv_obj_set_hidden(ctx->toastLabel, true);

    lv_display_t* disp = lv_display_get_default();
    if (disp) {
        ctx->displayRotation.store(lv_display_get_rotation(disp));
        lv_display_add_event_cb(disp, onDisplayRotation, LV_EVENT_RESOLUTION_CHANGED, ctx);
    }

    task_event_group_signal(ctx->eventGroup, ctx->windowBit);
}

void destroyWidgets(lv_event_t* event) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(event));

    lv_display_t* disp = lv_display_get_default();
    if (disp) lv_display_remove_event_cb_with_user_data(disp, onDisplayRotation, ctx);

    if (ctx->toastTimer != nullptr) {
        lv_timer_delete(ctx->toastTimer);
        ctx->toastTimer = nullptr;
    }

    if (ctx->toastLabel != nullptr) {
        lv_anim_delete(ctx->toastLabel, nullptr);
    }

    ctx->stopping.store(true);
    ctx->captureNext.store(false);

    if (ctx->previewCanvas != nullptr) {
        lv_obj_delete(ctx->previewCanvas);
    }
    ctx->previewCanvas = nullptr;
    ctx->previewContainer = nullptr;
    ctx->captureButton = nullptr;
    if (ctx->toastLabel != nullptr) {
        lv_obj_delete(ctx->toastLabel);
        ctx->toastLabel = nullptr;
    }
    task_event_group_signal(ctx->eventGroup, ctx->windowBit);
}

} // namespace

extern "C" int main(int argc, char* argv[]) {
    AppL10nScope l10n("tactility.camera");
    uint32_t appInstanceId = app_scheduler_current_app_id();
    Context ctx {};
    ctx.appInstanceId = appInstanceId;
    ctx.camHandleMutex = xSemaphoreCreateMutex();
    check(ctx.camHandleMutex != nullptr);

    Device* cameraDevice = nullptr;
    if (device_get_first_active_by_type(&CAMERA_TYPE, &cameraDevice) == ERROR_NONE) {
        ctx.hasCamera = true;
        ctx.hasFlash = camera_has_flash(cameraDevice);
        device_put(cameraDevice);
    }

    TaskEventGroup event_group {};
    task_event_group_construct(&event_group);
    ctx.eventGroup = &event_group;
    check(task_event_group_claim_bit(&event_group, &ctx.windowBit) == ERROR_NONE);

    AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    WindowId window = 0;
    // Without a window the app has no way to close, so it ends
    bool shouldClose = window_manager_open(appInstanceId, &event_group, &window, nullptr) != ERROR_NONE;
    while (!shouldClose) {
        uint32_t flags = 0;
        task_event_group_wait_any(&event_group, &flags, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            if (content.is_new) {
                createWidgets(content.root, &ctx);
                lv_obj_add_event_cb(content.root, destroyWidgets, LV_EVENT_DELETE, &ctx);
            }
            window_manager_end(window);
        }

        if ((flags & ctx.windowBit) != 0) updateCamera(&ctx);

        AppEvent event {};
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            switch (event.type) {
                case APP_EVENT_CLOSE:
                    shouldClose = true;
                    break;
                default:
                    break;
            }
            if (shouldClose) break;
        }
    }

    window_manager_close(window);
    stopCamera(&ctx);
    vSemaphoreDelete(ctx.camHandleMutex);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_release_bit(&event_group, ctx.windowBit);
    task_event_group_destruct(&event_group);

    return 0;
}
