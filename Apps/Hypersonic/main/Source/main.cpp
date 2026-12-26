#include "Audio.h"
#include "Game.h"
#include "Input.h"

#include <lvgl_window_manager/dialog.h>
#include <lvgl_window_manager/window_manager.h>

#include <app/event.h>
#include <app/scheduler.h>

#include <gfx/Gfx.h>

#include <tactility/check.h>
#include <tactility/device.h>
#include <tactility/drivers/display.h>
#include <tactility/drivers/gamepad.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/drivers/touch.h>
#include <tactility/drivers/trackball.h>
#include <tactility/freertos/task.h>
#include <tactility/log.h>
#include <tactility/module.h>
#include <tactility/time.h>

#include <lvgl/lvgl.h>
#include <lvgl/module.h>

#include <cstdlib>
#include <memory>

constexpr auto* TAG = "Hypersonic";

namespace {

// The logical frame. The PPA turns and scales it onto the panel; 320x180 is exactly 4x on the
// Tab5's 1280x720 landscape view and keeps the CPU-side drawing cheap.
constexpr int FRAME_WIDTH = 320;
constexpr int FRAME_HEIGHT = 180;

/** Shows an error dialog and waits for it to close. */
void showErrorAndWait(AppInstanceId appInstanceId, const char* message) {
    struct DialogState {
        TaskEventGroup eventGroup {};
        uint32_t closedBit = 0;
    } state;
    task_event_group_construct(&state.eventGroup);
    check(task_event_group_claim_bit(&state.eventGroup, &state.closedBit) == ERROR_NONE);
    AppEventSubscription subscription {};
    check(app_event_subscribe(&subscription, &state.eventGroup) == ERROR_NONE);
    WindowId window = 0;
    const bool opened = window_manager_open(appInstanceId, &state.eventGroup, &window, nullptr) == ERROR_NONE;

    static const char* const buttons[] = { "OK" };
    const error_t result = window_manager_alert_dialog(appInstanceId, "Error", message, buttons, 1, [](int32_t, void* userData) {
        auto* dialogState = static_cast<DialogState*>(userData);
        task_event_group_signal(&dialogState->eventGroup, dialogState->closedBit);
    }, &state);

    bool done = !opened || result != ERROR_NONE;
    while (!done) {
        uint32_t flags = 0;
        task_event_group_wait_any(&state.eventGroup, &flags, portMAX_DELAY);

        WindowContent content {};
        if (window_manager_begin(window, &content)) {
            // There's nothing to build behind the dialog
            window_manager_end(window);
        }

        done = (flags & state.closedBit) != 0;
        AppEvent event {};
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                done = true;
            }
        }
    }

    window_manager_close(window);
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_release_bit(&state.eventGroup, state.closedBit);
    task_event_group_destruct(&state.eventGroup);
}

} // namespace

namespace {

void mergeInputEdges(GameInput& target, const GameInput& source) {
    target.navUp = target.navUp || source.navUp;
    target.navDown = target.navDown || source.navDown;
    target.navLeft = target.navLeft || source.navLeft;
    target.navRight = target.navRight || source.navRight;
    target.confirm = target.confirm || source.confirm;
    target.pause = target.pause || source.pause;
    target.bomb = target.bomb || source.bomb;
    target.cheatToggle = target.cheatToggle || source.cheatToggle;
    if (source.tap) {
        if (!target.tap) {
            target.tapX = source.tapX;
            target.tapY = source.tapY;
        }
        target.tap = true;
    }
}

void clearInputEdges(GameInput& input) {
    input.navUp = false;
    input.navDown = false;
    input.navLeft = false;
    input.navRight = false;
    input.confirm = false;
    input.pause = false;
    input.bomb = false;
    input.tap = false;
    input.cheatToggle = false;
}

} // namespace

extern "C" {

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    const AppInstanceId appInstanceId = app_scheduler_current_app_id();

    TaskEventGroup closeGroup {};
    task_event_group_construct(&closeGroup);
    AppEventSubscription closeSubscription {};
    const bool closeSubscribed = app_event_subscribe(&closeSubscription, &closeGroup) == ERROR_NONE;

    Device* display = nullptr;
    if (device_get_first_active_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) {
        showErrorAndWait(appInstanceId, "No display device was found.");
        return 0;
    }

    if (!device_exists_of_type(&KEYBOARD_TYPE) &&
        !device_exists_of_type(&TOUCH_TYPE) &&
        !device_exists_of_type(&TRACKBALL_TYPE) &&
        !device_exists_of_type(&GAMEPAD_TYPE)) {
        device_put(display);
        showErrorAndWait(appInstanceId, "No input device was found.");
        return 0;
    }

    srand(static_cast<unsigned>(get_micros_since_boot()));

    // LVGL currently owns the display and its input devices.
    module_stop(&lvgl_module);

    gfx::Target target(display);
    if (!target.valid()) {
        module_start(&lvgl_module);
        device_put(display);
        showErrorAndWait(appInstanceId, "This display can't be used for direct rendering.");
        return 0;
    }

    // The game keeps at least its 320x180 design area, but grows the logical frame to match the
    // panel's aspect ratio so nothing is stretched: 4:3 panels get extra height (320x240), wider
    // than 16:9 panels get extra width. The transform then scales uniformly and fills the screen.
    const bool portrait = target.info().width < target.info().height;
    const int panelWidth = portrait ? target.info().height : target.info().width;
    const int panelHeight = portrait ? target.info().width : target.info().height;
    int frameWidth = FRAME_WIDTH;
    int frameHeight = FRAME_HEIGHT;
    if (static_cast<int64_t>(panelWidth) * FRAME_HEIGHT < static_cast<int64_t>(panelHeight) * FRAME_WIDTH) {
        // Narrower than 16:9: keep the width and add vertical room.
        frameHeight = static_cast<int>(
            (static_cast<int64_t>(FRAME_WIDTH) * panelHeight + panelWidth / 2) / panelWidth
        );
    } else {
        // Wider than 16:9: keep the height and add horizontal room.
        frameWidth = static_cast<int>(
            (static_cast<int64_t>(FRAME_HEIGHT) * panelWidth + panelHeight / 2) / panelHeight
        );
    }

    int inputRotation = 0;
    gfx::Transform transform = {
        .width = frameWidth,
        .height = frameHeight,
        .rotation = portrait ? 90 : 0,
    };
#ifndef ESP_PLATFORM
    // Bilinear looks better on a desktop/simulator; the S3 pays for every sample, and the PPA
    // ignores the flag on the Tab5.
    transform.smooth = true;
#endif
    if (target.set_transform(transform)) {
        inputRotation = portrait ? 1 : 0;
    }

    const gfx::Info& info = target.info();
    const gfx::Rect frameRect = target.get_frame_rect();
    LOG_I(
        TAG,
        "rendering %dx%d (rotation %d) onto %dx%d at %d,%d (%dx%d)",
        info.frameWidth,
        info.frameHeight,
        inputRotation,
        info.width,
        info.height,
        frameRect.x0,
        frameRect.y0,
        frameRect.width(),
        frameRect.height()
    );

    GameInputReader input;
    input.init(
        display,
        info.frameWidth,
        info.frameHeight,
        inputRotation,
        frameRect.x0,
        frameRect.y0,
        frameRect.width(),
        frameRect.height()
    );

    Audio audio;
    audio.init();
    // The pools are a few KB; keep them off the app task's small stack.
    auto game = std::make_unique<Game>(target, audio);

    if (!game->valid()) {
        audio.shutdown();
        game.reset();
        target.release();
        module_start(&lvgl_module);
        device_put(display);
        showErrorAndWait(appInstanceId, "Could not build the sprite atlas.");
        if (closeSubscribed) {
            app_event_unsubscribe(&closeSubscription);
        }
        task_event_group_destruct(&closeGroup);
        return 0;
    }

    constexpr uint64_t FRAME_US = 1000000 / 60;
    uint64_t nextFrame = get_micros_since_boot();
    uint64_t previousTime = nextFrame;
    float updateAccumulator = 0.0f;
    GameInput gameInput {};
    GameInput pendingInput {};
    while (!gameInput.quit) {
        input.poll(gameInput);
        if (gameInput.quit) {
            game->saveOnExit();
            break;
        }

        if (closeSubscribed) {
            AppEvent event {};
            while (app_event_poll(&closeSubscription, &event) == ERROR_NONE) {
                if (event.type == APP_EVENT_CLOSE) {
                    gameInput.quit = true;
                }
            }
            if (gameInput.quit) {
                game->saveOnExit();
                break;
            }
        }

        // Keep edge-triggered inputs pending until at least one logic step consumes them. A render
        // frame can pass without an update when the accumulator is just below 1/60 s.
        mergeInputEdges(pendingInput, gameInput);
        if (gameInput.tap) {
            pendingInput.tap = true;
            pendingInput.tapX = gameInput.tapX;
            pendingInput.tapY = gameInput.tapY;
        }

        // Keep game time independent of the render rate. The S3 presents a full 320x240 frame at
        // around 30 fps, so it runs two 60 Hz logic steps per rendered frame instead of slowing the
        // whole game down.
        const uint64_t now = get_micros_since_boot();
        float elapsed = static_cast<float>(now - previousTime) / 1000000.0f;
        previousTime = now;
        if (elapsed > 0.25f) {
            elapsed = 0.25f;
        }
        updateAccumulator += elapsed;

        // Edge-triggered input (menu confirms, taps, pause, bomb) is consumed once per rendered
        // frame, not once per catch-up step. Held input (movement/fire/touch) applies to every step.
        GameInput stepInput = gameInput;
        mergeInputEdges(stepInput, pendingInput);
        int steps = 0;
        while (updateAccumulator >= 1.0f / 60.0f && steps < 4) {
            game->update(1.0f / 60.0f, stepInput);
            updateAccumulator -= 1.0f / 60.0f;
            steps++;
            clearInputEdges(stepInput);
            stepInput.quit = false;
            if (game->quitRequested()) {
                break;
            }
        }
        if (steps > 0) {
            clearInputEdges(pendingInput);
        }
        if (game->quitRequested()) {
            game->saveOnExit();
            break;
        }
        // Don't let a long stall build a backlog that later causes a burst of updates.
        if (updateAccumulator > 0.1f) {
            updateAccumulator = 0.1f;
        }
        game->render();

#ifdef ESP_PLATFORM
        if (game->showFps()) {
            static uint64_t lastStatsUs = 0;
            const uint64_t nowUs = get_micros_since_boot();
            if (nowUs - lastStatsUs >= 2000000) {
                lastStatsUs = nowUs;
                const gfx::Stats& stats = target.stats();
                LOG_I(TAG, "frame: %d fps, draw %d us, present %d us, total %d us, %d dirty px",
                    game->fps(), stats.drawUs, stats.presentUs, stats.totalUs, stats.dirtyPixels);
            }
        }
#endif

        nextFrame += FRAME_US;
        const uint64_t afterRender = get_micros_since_boot();
        if (nextFrame > afterRender) {
            const uint32_t remainingMs = static_cast<uint32_t>((nextFrame - afterRender + 999) / 1000);
            vTaskDelay(pdMS_TO_TICKS(remainingMs));
        } else {
            // The panel is slower than 60 Hz. Yield for a tick so WiFi and the development server
            // keep running; a bare yield starves them because the render task never blocks long.
            nextFrame = afterRender;
            vTaskDelay(1);
        }
    }

    audio.shutdown();
    game.reset();
    target.release();
    device_put(display);

    if (closeSubscribed) {
        app_event_unsubscribe(&closeSubscription);
    }
    task_event_group_destruct(&closeGroup);

    if (!module_is_started(&lvgl_module)) {
        module_start(&lvgl_module);
    }

    return 0;
}

} // extern "C"
