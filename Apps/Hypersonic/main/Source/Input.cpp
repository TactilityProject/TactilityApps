#include "Input.h"

#ifdef ESP_PLATFORM
#include <UnitJoystick2.h>
#endif

#include <tactility/DeviceRef.hpp>
#include <tactility/device.h>
#include <tactility/drivers/display.h>
#include <tactility/drivers/gamepad.h>
#include <tactility/drivers/grove.h>
#include <tactility/drivers/i2c_controller.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/drivers/touch.h>
#include <tactility/drivers/trackball.h>
#include <tactility/log.h>
#include <tactility/time.h>

#include <algorithm>
#include <cmath>

namespace {

[[maybe_unused]] constexpr auto* TAG = "HypersonicInput";

constexpr uint32_t TRACKBALL_HOLD_MS = 220;
constexpr uint32_t TRACKBALL_EXIT_MS = 1500;
constexpr uint32_t TOUCH_EXIT_MS = 1500;
constexpr uint32_t TAP_MAX_MS = 400;
constexpr float TAP_MAX_DRIFT = 10.0f;

// The Unit-Joystick2's STM32 needs a STOP + 3 ms delay per register read, so keep the analogue
// poll fast enough to feel direct and read the button less often.
constexpr uint32_t UNIT_JOYSTICK_POLL_MS = 16;
constexpr uint32_t UNIT_JOYSTICK_BUTTON_EVERY = 2;
constexpr float UNIT_JOYSTICK_RANGE = 2048.0f;
constexpr float UNIT_JOYSTICK_DEAD_ZONE = 0.10f;
constexpr float UNIT_NAV_ON = 0.55f;
constexpr float UNIT_NAV_OFF = 0.30f;
constexpr uint32_t UNIT_NAV_REPEAT_FIRST_MS = 380;
constexpr uint32_t UNIT_NAV_REPEAT_MS = 140;
constexpr float GAMEPAD_STICK_RANGE = 32767.0f;
constexpr float GAMEPAD_DEAD_ZONE = 0.15f;

/** Scales a stick to -1..1 per axis with a round dead zone, so the drift of a stick at rest is ignored. */
void applyDeadZone(float nx, float ny, float deadZone, float& outX, float& outY) {
    const float magnitude = std::sqrt(nx * nx + ny * ny);
    if (magnitude <= deadZone) {
        outX = 0;
        outY = 0;
        return;
    }
    const float clamped = std::min(magnitude, 1.0f);
    const float scaled = (clamped - deadZone) / (1.0f - deadZone);
    outX = nx / magnitude * scaled;
    outY = ny / magnitude * scaled;
}

/** Finds the I2C controller exposed by the first Grove port that is in I2C mode. */
[[maybe_unused]] tt::DeviceRef findGroveI2cDevice() {
    struct Search {
        tt::DeviceRef result;
    } search;

    device_for_each_of_type(&GROVE_TYPE, &search, [](Device* grove, void* context) -> bool {
        auto* s = static_cast<Search*>(context);
        GroveMode mode = GROVE_MODE_DISABLED;
        if (grove_get_mode(grove, &mode) != ERROR_NONE || mode != GROVE_MODE_I2C) {
            return true;
        }
        device_for_each_child(grove, s, [](Device* child, void* ctx) -> bool {
            auto* inner = static_cast<Search*>(ctx);
            if (device_get_type(child) == &I2C_CONTROLLER_TYPE && device_is_ready(child)) {
                inner->result = child;
                return false;
            }
            return true;
        });
        return s->result == nullptr;
    });

    return search.result;
}

bool isLeft(uint32_t key) {
    return key == CODEPOINT_ARROW_LEFT || key == 'a' || key == 'A';
}

bool isRight(uint32_t key) {
    return key == CODEPOINT_ARROW_RIGHT || key == 'd' || key == 'D';
}

bool isUp(uint32_t key) {
    return key == CODEPOINT_ARROW_UP || key == 'w' || key == 'W';
}

bool isDown(uint32_t key) {
    return key == CODEPOINT_ARROW_DOWN || key == 's' || key == 'S';
}

bool isConfirm(uint32_t key) {
    // Space is kept as an alternative confirm so keyboard players don't lose the old habit.
    return key == CODEPOINT_ENTER || key == '\n' || key == '\r' || key == ' ';
}

bool isPause(uint32_t key) {
    return key == 'p' || key == 'P';
}

bool isBomb(uint32_t key) {
    return key == 'b' || key == 'B';
}

int clampCount(int value) {
    return value < 0 ? 0 : value;
}

float distanceSquared(float ax, float ay, float bx, float by) {
    const float dx = ax - bx;
    const float dy = ay - by;
    return dx * dx + dy * dy;
}

} // namespace

void GameInputReader::init(Device* display, int frameWidth, int frameHeight, int rotation,
                           int contentX, int contentY, int contentWidth, int contentHeight) {
    frameWidth_ = frameWidth;
    frameHeight_ = frameHeight;
    rotation_ = rotation & 3;
    if (display != nullptr) {
        panelWidth_ = display_get_resolution_x(display);
        panelHeight_ = display_get_resolution_y(display);
    }
    // Fall back to the whole panel if the caller doesn't know the content rectangle.
    if (contentWidth <= 0 || contentHeight <= 0) {
        contentX = 0;
        contentY = 0;
        contentWidth = panelWidth_;
        contentHeight = panelHeight_;
    }
    contentX_ = contentX;
    contentY_ = contentY;
    contentWidth_ = contentWidth;
    contentHeight_ = contentHeight;

    initUnitJoystick();
}

GameInputReader::~GameInputReader() {
#ifdef ESP_PLATFORM
    delete unitJoystick_;
#endif
}

void GameInputReader::initUnitJoystick() {
#ifdef ESP_PLATFORM
    auto* joystick = new UnitJoystick2();
    bool found = false;

    // Prefer the Grove port, which is usually the exposed one.
    tt::DeviceRef grove = findGroveI2cDevice();
    if (grove != nullptr && joystick->begin(grove)) {
        found = true;
    }

    // Fall back to every I2C controller so the unit also works when it is wired to another bus.
    if (!found) {
        struct Search {
            UnitJoystick2* joystick;
            Device* skip;
            bool* found;
        } search { joystick, grove, &found };

        device_for_each_of_type(&I2C_CONTROLLER_TYPE, &search, [](Device* device, void* context) -> bool {
            auto* s = static_cast<Search*>(context);
            if (device == s->skip || !device_is_ready(device)) {
                return true;
            }
            if (s->joystick->begin(device)) {
                *s->found = true;
                return false;
            }
            return true;
        });
    }

    if (found) {
        unitJoystick_ = joystick;
        unitJoystickReady_ = true;
        nextUnitPollMs_ = 0;
        LOG_I(TAG, "Unit-Joystick2 enabled");
    } else {
        delete joystick;
    }
#else
    // The simulator and desktop builds have no Grove bus.
#endif
}

void GameInputReader::pollUnitJoystick(uint32_t now) {
#ifdef ESP_PLATFORM
    if (!unitJoystickReady_) {
        return;
    }
    if (static_cast<int32_t>(now - nextUnitPollMs_) < 0) {
        return;
    }
    nextUnitPollMs_ = now + UNIT_JOYSTICK_POLL_MS;

    int16_t x = 0;
    int16_t y = 0;
    if (unitJoystick_->readXY12(&x, &y)) {
        // The unit reports screen-left/up as positive, so negate both axes.
        const float nx = -static_cast<float>(x) / UNIT_JOYSTICK_RANGE;
        const float ny = -static_cast<float>(y) / UNIT_JOYSTICK_RANGE;
        applyDeadZone(nx, ny, UNIT_JOYSTICK_DEAD_ZONE, unitStickX_, unitStickY_);
    } else {
        // A disconnected or unresponsive unit must not leave the ship drifting.
        unitStickX_ = 0;
        unitStickY_ = 0;
    }

    if (unitButtonPoll_++ % UNIT_JOYSTICK_BUTTON_EVERY == 0) {
        const bool pressed = unitJoystick_->isPressed();
        if (pressed && !unitButton_) {
            bombRequested_ = true;
            unitConfirmRequested_ = true;
        }
        unitButton_ = pressed;
    }
#else
    (void)now;
#endif
}

void GameInputReader::pollGamepads() {
    struct Combined {
        uint32_t buttons = 0;
        float stickX = 0;
        float stickY = 0;
    } combined;

    device_for_each_of_type(&GAMEPAD_TYPE, &combined, [](Device* device, void* context) -> bool {
        auto* c = static_cast<Combined*>(context);
        GamepadState state = {};
        if (!device_is_ready(device) || gamepad_get_state(device, &state) != ERROR_NONE) {
            return true;
        }
        c->buttons |= state.buttons;
        float x = 0;
        float y = 0;
        applyDeadZone(state.axes[GAMEPAD_AXIS_LEFT_X] / GAMEPAD_STICK_RANGE,
                      state.axes[GAMEPAD_AXIS_LEFT_Y] / GAMEPAD_STICK_RANGE, GAMEPAD_DEAD_ZONE, x, y);
        // With more than one gamepad, the stick that is moved furthest wins
        if (x * x + y * y > c->stickX * c->stickX + c->stickY * c->stickY) {
            c->stickX = x;
            c->stickY = y;
        }
        return true;
    });

    const uint32_t pressed = combined.buttons & ~gamepadButtons_;
    gamepadButtons_ = combined.buttons;
    gamepadStickX_ = combined.stickX;
    gamepadStickY_ = combined.stickY;

    const auto isPressed = [&combined](GamepadButton button) { return (combined.buttons & (1UL << button)) != 0; };
    const auto wasPressed = [pressed](GamepadButton button) { return (pressed & (1UL << button)) != 0; };
    gamepadMoveX_ = (isPressed(GAMEPAD_BUTTON_DPAD_RIGHT) ? 1 : 0) - (isPressed(GAMEPAD_BUTTON_DPAD_LEFT) ? 1 : 0);
    gamepadMoveY_ = (isPressed(GAMEPAD_BUTTON_DPAD_DOWN) ? 1 : 0) - (isPressed(GAMEPAD_BUTTON_DPAD_UP) ? 1 : 0);
    if (wasPressed(GAMEPAD_BUTTON_DPAD_LEFT)) navLeftEdge_ = true;
    if (wasPressed(GAMEPAD_BUTTON_DPAD_RIGHT)) navRightEdge_ = true;
    if (wasPressed(GAMEPAD_BUTTON_DPAD_UP)) navUpEdge_ = true;
    if (wasPressed(GAMEPAD_BUTTON_DPAD_DOWN)) navDownEdge_ = true;
    if (wasPressed(GAMEPAD_BUTTON_SOUTH)) confirmRequested_ = true;
    if (wasPressed(GAMEPAD_BUTTON_EAST) || wasPressed(GAMEPAD_BUTTON_WEST)) bombRequested_ = true;
    if (wasPressed(GAMEPAD_BUTTON_START)) pauseRequested_ = true;
    if (wasPressed(GAMEPAD_BUTTON_BACK)) quit_ = true;
}

void GameInputReader::updateStickNav(uint32_t now) {
    // A moved gamepad stick takes over from the Unit-Joystick2
    const bool gamepadStick = gamepadStickX_ != 0 || gamepadStickY_ != 0;
    stickX_ = gamepadStick ? gamepadStickX_ : unitStickX_;
    stickY_ = gamepadStick ? gamepadStickY_ : unitStickY_;

    // Translate the analogue stick into menu navigation edges with a hold repeat.
    const int prevX = stickDirX_;
    const int prevY = stickDirY_;
    auto updateAxis = [](float value, int& dir) {
        if (dir == 0) {
            if (value >= UNIT_NAV_ON) dir = 1;
            else if (value <= -UNIT_NAV_ON) dir = -1;
        } else if (value < UNIT_NAV_OFF && value > -UNIT_NAV_OFF) {
            dir = 0;
        } else if (dir > 0 && value <= -UNIT_NAV_ON) {
            dir = -1;
        } else if (dir < 0 && value >= UNIT_NAV_ON) {
            dir = 1;
        }
    };
    updateAxis(stickX_, stickDirX_);
    updateAxis(stickY_, stickDirY_);

    const bool directionChanged = stickDirX_ != prevX || stickDirY_ != prevY;
    bool repeat = false;
    if (directionChanged) {
        stickRepeatMs_ = now + UNIT_NAV_REPEAT_FIRST_MS;
    } else if ((stickDirX_ != 0 || stickDirY_ != 0) &&
               static_cast<int32_t>(now - stickRepeatMs_) >= 0) {
        repeat = true;
        stickRepeatMs_ = now + UNIT_NAV_REPEAT_MS;
    }

    const bool emitX = stickDirX_ != 0 && (stickDirX_ != prevX || repeat);
    const bool emitY = stickDirY_ != 0 && (stickDirY_ != prevY || repeat);
    if (emitX) {
        if (stickDirX_ > 0) navRightEdge_ = true;
        else navLeftEdge_ = true;
    }
    if (emitY) {
        if (stickDirY_ > 0) navDownEdge_ = true;
        else navUpEdge_ = true;
    }
}

bool GameInputReader::keyDown(uint32_t key) const {
    for (uint32_t held : heldKeys_) {
        if (held == key) {
            return true;
        }
    }
    return false;
}

void GameInputReader::keyPress(uint32_t key) {
    for (uint32_t& held : heldKeys_) {
        if (held == 0) {
            held = key;
            return;
        }
    }
}

void GameInputReader::keyRelease(uint32_t key) {
    for (uint32_t& held : heldKeys_) {
        if (held == key) {
            held = 0;
            return;
        }
    }
}

void GameInputReader::handleKey(uint32_t key, bool pressed) {
    // Feed the hidden cheat from raw press events with their own debounce. This stays reliable even
    // if a keyboard driver repeats press events or drops a release, and it is case-insensitive.
    if (pressed && ((key >= 'A' && key <= 'Z') || (key >= 'a' && key <= 'z'))) {
        const uint32_t now = get_millis();
        if (key != cheatLastKey_ || now - cheatLastKeyMs_ >= 250) {
            cheatLastKey_ = key;
            cheatLastKeyMs_ = now;
            if (cheatLength_ > 0 && now - cheatLastMs_ > 2000) {
                cheatLength_ = 0;
            }
            cheatLastMs_ = now;

            char c = static_cast<char>(key);
            if (c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - 'a' + 'A');
            }

            // Only the three letters matter. Movement/menu keys are ignored, so a stray S/W/A/D
            // between the letters cannot break the sequence.
            if (c == 'G') {
                cheatBuffer_[0] = 'G';
                cheatLength_ = 1;
            } else if (c == 'O' && cheatLength_ == 1 && cheatBuffer_[0] == 'G') {
                cheatBuffer_[1] = 'O';
                cheatLength_ = 2;
            } else if (c == 'D' && cheatLength_ == 2 &&
                       cheatBuffer_[0] == 'G' && cheatBuffer_[1] == 'O') {
                cheatRequested_ = true;
                cheatLength_ = 0;
            } else if (c == 'O' || c == 'D') {
                cheatLength_ = 0;
            }
        }
    }

    // Some keyboard drivers (and the desktop simulator) repeat the press event while a key is held.
    // Only act on real transitions so one tap can't confirm twice or fire a burst of bombs.
    const bool wasDown = keyDown(key);
    if (pressed == wasDown) {
        return;
    }
    if (pressed) {
        keyPress(key);
        // Record edges even when the matching release also arrives in this poll. The held counters
        // still drive movement and suppress repeated press events.
        if (isLeft(key)) navLeftEdge_ = true;
        if (isRight(key)) navRightEdge_ = true;
        if (isUp(key)) navUpEdge_ = true;
        if (isDown(key)) navDownEdge_ = true;
        if (isConfirm(key)) confirmRequested_ = true;
    } else {
        keyRelease(key);
    }

    if (key == CODEPOINT_ESCAPE) {
        if (pressed) quit_ = true;
        return;
    }
    if (isPause(key)) {
        if (pressed) pauseRequested_ = true;
        return;
    }
    if (isBomb(key)) {
        if (pressed) bombRequested_ = true;
        return;
    }

    const int delta = pressed ? 1 : -1;
    if (isLeft(key)) leftHeld_ = clampCount(leftHeld_ + delta);
    if (isRight(key)) rightHeld_ = clampCount(rightHeld_ + delta);
    if (isUp(key)) upHeld_ = clampCount(upHeld_ + delta);
    if (isDown(key)) downHeld_ = clampCount(downHeld_ + delta);
    if (isConfirm(key)) enterHeld_ = clampCount(enterHeld_ + delta);
}

void GameInputReader::mapTouch(uint16_t panelX, uint16_t panelY, float& outX, float& outY) const {
    if (frameWidth_ <= 0 || frameHeight_ <= 0 || contentWidth_ <= 0 || contentHeight_ <= 0) {
        outX = 0;
        outY = 0;
        return;
    }

    // The panel is in its native coordinates; the logical frame was rotated and scaled into the
    // content rectangle on it. Invert the same mapping the transform applies.
    const float lx = static_cast<float>(panelX) - static_cast<float>(contentX_);
    const float ly = static_cast<float>(panelY) - static_cast<float>(contentY_);
    switch (rotation_) {
        case 1: // 90 degrees counter-clockwise
            outX = (static_cast<float>(contentHeight_ - 1) - ly) * frameWidth_ / contentHeight_;
            outY = lx * frameHeight_ / contentWidth_;
            break;
        case 2:
            outX = (static_cast<float>(contentWidth_ - 1) - lx) * frameWidth_ / contentWidth_;
            outY = (static_cast<float>(contentHeight_ - 1) - ly) * frameHeight_ / contentHeight_;
            break;
        case 3:
            outX = ly * frameWidth_ / contentHeight_;
            outY = (static_cast<float>(contentWidth_ - 1) - lx) * frameHeight_ / contentWidth_;
            break;
        default:
            outX = lx * frameWidth_ / contentWidth_;
            outY = ly * frameHeight_ / contentHeight_;
            break;
    }

    // Touches on the letterbox bars clamp to the nearest frame edge.
    outX = std::clamp(outX, 0.0f, static_cast<float>(frameWidth_ - 1));
    outY = std::clamp(outY, 0.0f, static_cast<float>(frameHeight_ - 1));
}

bool GameInputReader::inUiZone(float x, float y) const {
    // The pause icon lives in the top-right corner. Starting a touch there must not yank the ship.
    if (y < 28.0f && x > static_cast<float>(frameWidth_) - 44.0f) {
        return true;
    }
    // The loadout bar owns the bottom strip, so tapping a slot doesn't steer.
    if (y > static_cast<float>(frameHeight_) - 22.0f) {
        return true;
    }
    // The on-screen bomb button lives above the bottom-right HUD.
    if (x > static_cast<float>(frameWidth_) - 70.0f &&
        y > static_cast<float>(frameHeight_) - 48.0f) {
        return true;
    }
    return false;
}

void GameInputReader::poll(GameInput& input) {
    input = {};
    pauseRequested_ = false;
    bombRequested_ = false;
    confirmRequested_ = false;
    cheatRequested_ = false;
    navLeftEdge_ = false;
    navRightEdge_ = false;
    navUpEdge_ = false;
    navDownEdge_ = false;

    // Keyboards can appear/disappear (the simulator's remote keyboard is per development session).
    device_for_each_of_type(&KEYBOARD_TYPE, this, [](Device* device, void* context) -> bool {
        auto* self = static_cast<GameInputReader*>(context);
        KeyboardKeyData data = {};
        int guard = 0;
        while (keyboard_read_key(device, &data) == ERROR_NONE && guard++ < 32) {
            self->handleKey(data.key, data.pressed);
            if (!data.continue_reading) {
                break;
            }
            data = {};
        }
        return true;
    });

    const uint32_t now = get_millis();

    device_for_each_of_type(&TRACKBALL_TYPE, this, [](Device* device, void* context) -> bool {
        auto* self = static_cast<GameInputReader*>(context);
        const uint32_t nowMs = get_millis();
        int32_t dx = 0;
        int32_t dy = 0;
        if (trackball_read_delta(device, &dx, &dy) == ERROR_NONE) {
            if (dx < 0) {
                self->leftUntil_ = nowMs + TRACKBALL_HOLD_MS;
                self->navLeftEdge_ = true;
            }
            if (dx > 0) {
                self->rightUntil_ = nowMs + TRACKBALL_HOLD_MS;
                self->navRightEdge_ = true;
            }
            if (dy < 0) {
                self->upUntil_ = nowMs + TRACKBALL_HOLD_MS;
                self->navUpEdge_ = true;
            }
            if (dy > 0) {
                self->downUntil_ = nowMs + TRACKBALL_HOLD_MS;
                self->navDownEdge_ = true;
            }
        }

        bool pressed = false;
        if (trackball_get_button_pressed(device, &pressed) == ERROR_NONE) {
            if (pressed && !self->trackballPressed_) {
                self->trackballPressed_ = true;
                self->trackballPressedAt_ = nowMs;
                self->confirmRequested_ = true;
            } else if (!pressed && self->trackballPressed_) {
                self->trackballPressed_ = false;
            }
            if (self->trackballPressed_ && nowMs - self->trackballPressedAt_ >= TRACKBALL_EXIT_MS) {
                self->quit_ = true;
            }
        }
        return true;
    });

    struct TouchContext {
        GameInputReader* reader;
        GameInput* input;
    } touchContext { this, &input };

    device_for_each_of_type(&TOUCH_TYPE, &touchContext, [](Device* device, void* context) -> bool {
        auto* touch = static_cast<TouchContext*>(context);
        auto* self = touch->reader;
        const uint32_t nowMs = get_millis();
        uint16_t xs[2] = {};
        uint16_t ys[2] = {};
        uint16_t strengths[2] = {};
        uint8_t count = 0;
        touch_read_data(device, 0);
        if (!touch_get_touched_points(device, xs, ys, strengths, &count, 2)) {
            count = 0;
        }

        if (count >= 2) {
            if (!self->multiTouchWas_) {
                self->multiTouchWas_ = true;
                self->bombRequested_ = true;
            }
            if (self->multiTouchSince_ == 0) {
                self->multiTouchSince_ = nowMs;
            } else if (nowMs - self->multiTouchSince_ >= TOUCH_EXIT_MS) {
                self->quit_ = true;
            }
            self->lastTouchActive_ = false;
            self->touchWasDown_ = false;
            self->touchIsUi_ = false;
        } else {
            self->multiTouchSince_ = 0;
            self->multiTouchWas_ = false;

            if (count == 1) {
                float mappedX = 0;
                float mappedY = 0;
                self->mapTouch(xs[0], ys[0], mappedX, mappedY);
                if (!self->touchWasDown_) {
                    self->touchWasDown_ = true;
                    self->touchMoved_ = false;
                    self->touchIsUi_ = self->inUiZone(mappedX, mappedY);
                    self->touchStartMs_ = nowMs;
                    self->touchStartX_ = mappedX;
                    self->touchStartY_ = mappedY;
                } else if (distanceSquared(mappedX, mappedY, self->touchStartX_, self->touchStartY_) >
                               TAP_MAX_DRIFT * TAP_MAX_DRIFT) {
                    self->touchMoved_ = true;
                }
                self->lastTouchActive_ = !self->touchIsUi_;
                self->lastTouchX_ = mappedX;
                self->lastTouchY_ = mappedY;
            } else {
                if (self->touchWasDown_ && !self->touchMoved_ &&
                    nowMs - self->touchStartMs_ <= TAP_MAX_MS) {
                    // UI-zone touches still produce taps; touchIsUi_ only stops them steering.
                    touch->input->tap = true;
                    touch->input->tapX = self->touchStartX_;
                    touch->input->tapY = self->touchStartY_;
                }
                self->touchWasDown_ = false;
                self->touchIsUi_ = false;
                self->lastTouchActive_ = false;
            }
        }
        return true;
    });

    input.moveX = static_cast<float>(rightHeld_ - leftHeld_);
    input.moveY = static_cast<float>(downHeld_ - upHeld_);
    if (static_cast<int32_t>(rightUntil_ - now) > 0) input.moveX += 1;
    if (static_cast<int32_t>(leftUntil_ - now) > 0) input.moveX -= 1;
    if (static_cast<int32_t>(downUntil_ - now) > 0) input.moveY += 1;
    if (static_cast<int32_t>(upUntil_ - now) > 0) input.moveY -= 1;

    pollUnitJoystick(now);
    pollGamepads();
    updateStickNav(now);
    input.moveX += static_cast<float>(gamepadMoveX_);
    input.moveY += static_cast<float>(gamepadMoveY_);

    input.navUp = navUpEdge_ || (upHeld_ > lastUpHeld_);
    input.navDown = navDownEdge_ || (downHeld_ > lastDownHeld_);
    input.navLeft = navLeftEdge_ || (leftHeld_ > lastLeftHeld_);
    input.navRight = navRightEdge_ || (rightHeld_ > lastRightHeld_);
    input.confirm = (enterHeld_ > lastEnterHeld_) || confirmRequested_ ||
                    unitConfirmRequested_;
    unitConfirmRequested_ = false;
    input.pause = pauseRequested_;
    input.bomb = bombRequested_;
    input.cheatToggle = cheatRequested_;
    cheatRequested_ = false;

    input.touchActive = lastTouchActive_;
    input.touchX = lastTouchX_;
    input.touchY = lastTouchY_;
    input.stickX = stickX_;
    input.stickY = stickY_;
    input.stickPresent = unitJoystickReady_;
    input.quit = quit_;

    lastLeftHeld_ = leftHeld_;
    lastRightHeld_ = rightHeld_;
    lastUpHeld_ = upHeld_;
    lastDownHeld_ = downHeld_;
    lastEnterHeld_ = enterHeld_;
}
