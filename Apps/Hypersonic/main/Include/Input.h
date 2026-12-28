#pragma once

#include <cstdint>

/** In offset touch mode the ship target sits this far right of the finger. */
constexpr float TOUCH_SHIP_OFFSET_X = 34.0f;

class UnitJoystick2;

/** One frame of player intent. Touch coordinates are in logical frame pixels. */
struct GameInput {
    float moveX = 0;
    float moveY = 0;

    bool touchActive = false;
    float touchX = 0;
    float touchY = 0;

    /** Physical joystick or gamepad stick axes in -1..1 (screen axes, dead zone already applied). */
    float stickX = 0;
    float stickY = 0;
    bool stickPresent = false;

    /** A short, still touch ended this frame (menu tap). */
    bool tap = false;
    float tapX = 0;
    float tapY = 0;

    /** Menu navigation edges. */
    bool navUp = false;
    bool navDown = false;
    bool navLeft = false;
    bool navRight = false;

    /** Confirm edge: Enter, Space, Z/X, trackball click or a touch tap. */
    bool confirm = false;
    /** Pause key edge ('P'). */
    bool pause = false;
    /** Bomb edge ('B', the first frame of a two-finger touch or the joystick button). */
    bool bomb = false;

    /** Hidden cheat: set for one frame when the typed sequence completes. */
    bool cheatToggle = false;

    bool quit = false;
};

/**
 * Keyboard, trackball, touch and optional M5Stack Unit-Joystick2 input for hypersonic.
 *
 * Keyboard: arrows/WASD move, Enter/Space confirm menu rows, P pauses, B drops a bomb, Escape
 * exits. Trackball: roll to move, click to confirm. Touch: the ship follows the touch with a
 * rightward offset and the ship auto-fires; a still tap activates menu rows (or the pause icon
 * in-game), a two-finger tap bombs and a 1.5 s two-finger hold exits. A Unit-Joystick2 on the Grove
 * I2C port moves the ship and its button drops a bomb (or confirms menu rows). Gamepad: left stick
 * or D-pad to move, A confirms, B or X drops a bomb, Start pauses and Back exits.
 */
class GameInputReader {
public:
    ~GameInputReader();

    /**
     * @param content panel rectangle covered by the logical frame (excludes letterbox bars)
     */
    void init(
        struct Device* display,
        int frameWidth,
        int frameHeight,
        int rotation,
        int contentX,
        int contentY,
        int contentWidth,
        int contentHeight
    );

    void poll(GameInput& input);

private:
    void handleKey(uint32_t key, bool pressed);
    bool keyDown(uint32_t key) const;
    void keyPress(uint32_t key);
    void keyRelease(uint32_t key);
    void mapTouch(uint16_t panelX, uint16_t panelY, float& outX, float& outY) const;
    bool inUiZone(float x, float y) const;
    void initUnitJoystick();
    void pollUnitJoystick(uint32_t now);
    void pollGamepads();
    void updateStickNav(uint32_t now);

    int frameWidth_ = 0;
    int frameHeight_ = 0;
    int rotation_ = 0;
    uint16_t panelWidth_ = 0;
    uint16_t panelHeight_ = 0;
    int contentX_ = 0;
    int contentY_ = 0;
    int contentWidth_ = 0;
    int contentHeight_ = 0;

    int leftHeld_ = 0;
    int rightHeld_ = 0;
    int upHeld_ = 0;
    int downHeld_ = 0;
    int enterHeld_ = 0;

    // Physical keys currently held, so repeated press events from a keyboard driver count once.
    uint32_t heldKeys_[16] = {};

    int lastLeftHeld_ = 0;
    int lastRightHeld_ = 0;
    int lastUpHeld_ = 0;
    int lastDownHeld_ = 0;
    int lastEnterHeld_ = 0;

    uint32_t leftUntil_ = 0;
    uint32_t rightUntil_ = 0;
    uint32_t upUntil_ = 0;
    uint32_t downUntil_ = 0;

    // Trackball edges seen since the previous poll.
    bool navLeftEdge_ = false;
    bool navRightEdge_ = false;
    bool navUpEdge_ = false;
    bool navDownEdge_ = false;

    bool trackballPressed_ = false;
    uint32_t trackballPressedAt_ = 0;
    uint32_t multiTouchSince_ = 0;
    bool multiTouchWas_ = false;

    bool touchWasDown_ = false;
    bool touchMoved_ = false;
    bool touchIsUi_ = false;
    uint32_t touchStartMs_ = 0;
    float touchStartX_ = 0;
    float touchStartY_ = 0;
    bool lastTouchActive_ = false;
    float lastTouchX_ = 0;
    float lastTouchY_ = 0;

    // Optional Unit-Joystick2 on the Grove I2C bus.
    UnitJoystick2* unitJoystick_ = nullptr;
    bool unitJoystickReady_ = false;
    uint32_t nextUnitPollMs_ = 0;
    float unitStickX_ = 0;
    float unitStickY_ = 0;
    // The stick that moves the ship: a moved gamepad stick, else the Unit-Joystick2
    float stickX_ = 0;
    float stickY_ = 0;
    int stickDirX_ = 0;
    int stickDirY_ = 0;
    uint32_t stickRepeatMs_ = 0;
    bool unitButton_ = false;
    uint32_t unitButtonPoll_ = 0;
    bool unitConfirmRequested_ = false;
    // Gamepads, all combined
    uint32_t gamepadButtons_ = 0;
    float gamepadStickX_ = 0;
    float gamepadStickY_ = 0;
    int gamepadMoveX_ = 0;
    int gamepadMoveY_ = 0;

    bool pauseRequested_ = false;
    bool bombRequested_ = false;
    bool confirmRequested_ = false;
    bool cheatRequested_ = false;
    bool quit_ = false;

    // Rolling buffer for the hidden keyboard cheat word.
    char cheatBuffer_[3] = {};
    int cheatLength_ = 0;
    uint32_t cheatLastMs_ = 0;
    uint32_t cheatLastKey_ = 0;
    uint32_t cheatLastKeyMs_ = 0;
};
