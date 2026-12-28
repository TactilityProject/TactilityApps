// SPDX-License-Identifier: GPL-3.0-only
#include "Xpad.h"

#include <tactility/concurrent/mutex.h>
#include <tactility/device.h>
#include <tactility/drivers/gamepad.h>
#include <tactility/drivers/hid.h>
#include <tactility/log.h>
#include <tactility/Memory.hpp>

#include <cstdio>

#define TAG "xpad"

namespace {

constexpr uint16_t PAGE_PHYSICAL_INPUT_DEVICE = 0x0F;
constexpr uint16_t USAGE_SYSTEM_MAIN_MENU = 0x85;
constexpr uint16_t USAGE_CONSUMER_RECORD = 0xB2;
constexpr uint16_t USAGE_CONSUMER_AC_HOME = 0x223;
constexpr uint16_t USAGE_CONSUMER_AC_BACK = 0x224;

constexpr size_t MAX_FIELDS = 48;
constexpr size_t NAME_SIZE = 32;
constexpr int64_t STICK_MIN = -32768;
constexpr int64_t AXIS_MAX = 32767;

constexpr uint8_t RUMBLE_REPORT_ID = 3;
constexpr size_t RUMBLE_REPORT_SIZE = 8;
constexpr uint8_t RUMBLE_ENABLE_WEAK = 1 << 0;
constexpr uint8_t RUMBLE_ENABLE_STRONG = 1 << 1;
constexpr uint32_t RUMBLE_STEP_MAX = 255;

constexpr uint32_t DPAD_BUTTONS = (1UL << GAMEPAD_BUTTON_DPAD_UP) | (1UL << GAMEPAD_BUTTON_DPAD_DOWN) |
    (1UL << GAMEPAD_BUTTON_DPAD_LEFT) | (1UL << GAMEPAD_BUTTON_DPAD_RIGHT);

constexpr uint8_t HAT_DIRECTIONS[] = {
    GAMEPAD_HAT_UP,
    GAMEPAD_HAT_UP | GAMEPAD_HAT_RIGHT,
    GAMEPAD_HAT_RIGHT,
    GAMEPAD_HAT_DOWN | GAMEPAD_HAT_RIGHT,
    GAMEPAD_HAT_DOWN,
    GAMEPAD_HAT_DOWN | GAMEPAD_HAT_LEFT,
    GAMEPAD_HAT_LEFT,
    GAMEPAD_HAT_UP | GAMEPAD_HAT_LEFT,
};

enum class ControlKind {
    None,
    Button,
    Axis,
    Trigger,
    Hat,
};

struct Control {
    ControlKind kind;
    uint8_t index;
};

struct Xpad {
    Device* hid = nullptr;
    Device gamepad {};
    char gamepad_name[NAME_SIZE] {};
    bool gamepad_added = false;
    HidField fields[MAX_FIELDS] {};
    size_t field_count = 0;
    uint8_t rumble_report_id = RUMBLE_REPORT_ID;
    Mutex mutex {};
    GamepadInfo info {};
    GamepadState state {};
};

Xpad* get_context(Device* device) {
    return static_cast<Xpad*>(device_get_driver_data(device));
}

/** Button page usages of the controller, from 1 */
int8_t button_of_usage(uint16_t usage) {
    switch (usage) {
        case 1: return GAMEPAD_BUTTON_SOUTH;
        case 2: return GAMEPAD_BUTTON_EAST;
        case 4: return GAMEPAD_BUTTON_WEST;
        case 5: return GAMEPAD_BUTTON_NORTH;
        case 7: return GAMEPAD_BUTTON_LEFT_SHOULDER;
        case 8: return GAMEPAD_BUTTON_RIGHT_SHOULDER;
        case 11: return GAMEPAD_BUTTON_BACK;
        case 12: return GAMEPAD_BUTTON_START;
        case 13: return GAMEPAD_BUTTON_GUIDE;
        case 14: return GAMEPAD_BUTTON_LEFT_STICK;
        case 15: return GAMEPAD_BUTTON_RIGHT_STICK;
        default: return -1;
    }
}

Control control_of(uint16_t page, uint16_t usage) {
    auto button = [](int8_t index) {
        return index < 0 ? Control { ControlKind::None, 0 } : Control { ControlKind::Button, static_cast<uint8_t>(index) };
    };
    switch (page) {
        case HID_PAGE_BUTTON:
            return button(button_of_usage(usage));
        case HID_PAGE_GENERIC_DESKTOP:
            switch (usage) {
                case HID_USAGE_GENERIC_DESKTOP_X: return { ControlKind::Axis, GAMEPAD_AXIS_LEFT_X };
                case HID_USAGE_GENERIC_DESKTOP_Y: return { ControlKind::Axis, GAMEPAD_AXIS_LEFT_Y };
                case HID_USAGE_GENERIC_DESKTOP_Z: return { ControlKind::Axis, GAMEPAD_AXIS_RIGHT_X };
                case HID_USAGE_GENERIC_DESKTOP_RZ: return { ControlKind::Axis, GAMEPAD_AXIS_RIGHT_Y };
                case HID_USAGE_GENERIC_DESKTOP_HAT_SWITCH: return { ControlKind::Hat, 0 };
                case USAGE_SYSTEM_MAIN_MENU: return button(GAMEPAD_BUTTON_GUIDE);
                default: return { ControlKind::None, 0 };
            }
        case HID_PAGE_SIMULATION:
            switch (usage) {
                case HID_USAGE_SIMULATION_BRAKE: return { ControlKind::Trigger, GAMEPAD_AXIS_LEFT_TRIGGER };
                case HID_USAGE_SIMULATION_ACCELERATOR: return { ControlKind::Trigger, GAMEPAD_AXIS_RIGHT_TRIGGER };
                default: return { ControlKind::None, 0 };
            }
        case HID_PAGE_CONSUMER:
            switch (usage) {
                case USAGE_CONSUMER_AC_HOME: return button(GAMEPAD_BUTTON_GUIDE);
                case USAGE_CONSUMER_AC_BACK: return button(GAMEPAD_BUTTON_BACK);
                case USAGE_CONSUMER_RECORD: return button(GAMEPAD_BUTTON_MISC);
                default: return { ControlKind::None, 0 };
            }
        default:
            return { ControlKind::None, 0 };
    }
}

int16_t scale_axis(const HidField& field, int32_t value, bool trigger) {
    if (field.logical_max <= field.logical_min) {
        return 0;
    }
    const int64_t range = static_cast<int64_t>(field.logical_max) - field.logical_min;
    int64_t offset = static_cast<int64_t>(value) - field.logical_min;
    offset = offset < 0 ? 0 : (offset > range ? range : offset);
    if (trigger) {
        return static_cast<int16_t>(offset * AXIS_MAX / range);
    }
    return static_cast<int16_t>(offset * (AXIS_MAX - STICK_MIN) / range + STICK_MIN);
}

/** @return GAMEPAD_HAT_* bits, none in the null state */
uint8_t hat_direction(const HidField& field, int32_t value) {
    if (value < field.logical_min || value > field.logical_max || field.logical_max - field.logical_min != 7) {
        return 0;
    }
    return HAT_DIRECTIONS[value - field.logical_min];
}

/** Adds the controls of an input field to the info */
void add_to_info(GamepadInfo& info, const HidField& field) {
    for (uint32_t usage = field.usage_min; usage <= field.usage_max; usage++) {
        const Control control = control_of(field.usage_page, static_cast<uint16_t>(usage));
        switch (control.kind) {
            case ControlKind::Button:
                info.buttons |= 1UL << control.index;
                break;
            case ControlKind::Axis:
            case ControlKind::Trigger:
                info.axes |= 1U << control.index;
                break;
            case ControlKind::Hat:
                info.buttons |= DPAD_BUTTONS;
                break;
            case ControlKind::None:
                break;
        }
    }
}

void handle_report(Xpad& context, uint8_t report_id, const uint8_t* data, size_t length) {
    uint32_t owned_buttons = 0;
    uint32_t pressed = 0;
    uint8_t owned_axes = 0;
    int16_t axes[GAMEPAD_AXIS_MAX] = {};
    bool has_fields = false;

    // A short report would read its missing values as 0, which is full deflection for an unsigned stick
    for (size_t i = 0; i < context.field_count; i++) {
        const auto& field = context.fields[i];
        if (field.type != HID_REPORT_INPUT || field.report_id != report_id) {
            continue;
        }
        const uint32_t bit_end = field.bit_offset + static_cast<uint32_t>(field.count) * field.bit_size;
        if ((bit_end + 7) / 8 > length) {
            return;
        }
    }

    for (size_t i = 0; i < context.field_count; i++) {
        const auto& field = context.fields[i];
        if (field.type != HID_REPORT_INPUT || field.report_id != report_id) {
            continue;
        }
        has_fields = true;
        const bool variable = (field.flags & HID_FIELD_FLAG_VARIABLE) != 0;
        if (!variable) {
            // Every button of an array field is released unless one of its values selects it
            for (uint32_t usage = field.usage_min; usage <= field.usage_max; usage++) {
                const Control control = control_of(field.usage_page, static_cast<uint16_t>(usage));
                if (control.kind == ControlKind::Button) {
                    owned_buttons |= 1UL << control.index;
                }
            }
        }
        for (uint16_t k = 0; k < field.count; k++) {
            const int32_t value = hid_field_get_value(&field, data, length, k);
            const uint16_t usage = hid_field_get_usage(&field, k, value);
            const Control control = control_of(field.usage_page, usage);
            switch (control.kind) {
                case ControlKind::Button:
                    owned_buttons |= 1UL << control.index;
                    if (!variable || value != 0) {
                        pressed |= 1UL << control.index;
                    }
                    break;
                case ControlKind::Axis:
                case ControlKind::Trigger:
                    owned_axes |= 1U << control.index;
                    axes[control.index] = scale_axis(field, value, control.kind == ControlKind::Trigger);
                    break;
                case ControlKind::Hat: {
                    const uint8_t direction = hat_direction(field, value);
                    owned_buttons |= DPAD_BUTTONS;
                    pressed |= (direction & GAMEPAD_HAT_UP) != 0 ? 1UL << GAMEPAD_BUTTON_DPAD_UP : 0;
                    pressed |= (direction & GAMEPAD_HAT_DOWN) != 0 ? 1UL << GAMEPAD_BUTTON_DPAD_DOWN : 0;
                    pressed |= (direction & GAMEPAD_HAT_LEFT) != 0 ? 1UL << GAMEPAD_BUTTON_DPAD_LEFT : 0;
                    pressed |= (direction & GAMEPAD_HAT_RIGHT) != 0 ? 1UL << GAMEPAD_BUTTON_DPAD_RIGHT : 0;
                    break;
                }
                case ControlKind::None:
                    break;
            }
        }
    }
    if (!has_fields || !context.gamepad_added) {
        return;
    }

    mutex_lock(&context.mutex);
    const GamepadState previous = context.state;
    // Several usages (e.g. two Guide usages) can share a button
    context.state.buttons = (context.state.buttons & ~owned_buttons) | pressed;
    for (size_t a = 0; a < GAMEPAD_AXIS_MAX; a++) {
        if ((owned_axes & (1U << a)) != 0) {
            context.state.axes[a] = axes[a];
        }
    }
    const GamepadState current = context.state;
    mutex_unlock(&context.mutex);
    gamepad_publish(&context.gamepad, &previous, &current);
}

error_t gamepad_get_info_impl(Device* device, GamepadInfo* out_info) {
    *out_info = get_context(device)->info;
    return ERROR_NONE;
}

error_t gamepad_get_state_impl(Device* device, GamepadState* out_state) {
    auto* context = get_context(device);
    mutex_lock(&context->mutex);
    *out_state = context->state;
    mutex_unlock(&context->mutex);
    return ERROR_NONE;
}

uint8_t rumble_magnitude(uint16_t magnitude) {
    return static_cast<uint8_t>(static_cast<uint32_t>(magnitude) * 100 / UINT16_MAX);
}

error_t gamepad_set_rumble_impl(Device* device, uint16_t low_frequency, uint16_t high_frequency, uint32_t duration_ms) {
    auto* context = get_context(device);
    // The controller rumbles for a step of up to 2.55 seconds, repeated loop_count more times
    uint32_t steps = (duration_ms + 9) / 10;
    uint32_t loops = 0;
    if (steps > RUMBLE_STEP_MAX) {
        loops = (steps - 1) / RUMBLE_STEP_MAX;
        loops = loops > RUMBLE_STEP_MAX ? RUMBLE_STEP_MAX : loops;
        steps = RUMBLE_STEP_MAX;
    }
    const uint8_t report[RUMBLE_REPORT_SIZE] = {
        RUMBLE_ENABLE_WEAK | RUMBLE_ENABLE_STRONG,
        0,
        0,
        rumble_magnitude(low_frequency),
        rumble_magnitude(high_frequency),
        static_cast<uint8_t>(steps),
        0,
        static_cast<uint8_t>(loops),
    };
    return hid_send_report(context->hid, HID_REPORT_OUTPUT, context->rumble_report_id, report, sizeof(report));
}

const GamepadApi GAMEPAD_API = {
    .get_info = gamepad_get_info_impl,
    .get_state = gamepad_get_state_impl,
    .set_rumble = gamepad_set_rumble_impl,
};

error_t add_gamepad(Xpad& context) {
    snprintf(context.gamepad_name, NAME_SIZE, "%s_gamepad", context.hid->name);
    context.gamepad = Device {};
    context.gamepad.name = context.gamepad_name;
    error_t error = device_construct(&context.gamepad);
    if (error != ERROR_NONE) {
        return error;
    }
    device_set_driver_data(&context.gamepad, &context);
    device_set_parent(&context.gamepad, context.hid);
    device_set_driver(&context.gamepad, &xpad_gamepad_driver);
    error = device_add(&context.gamepad);
    if (error == ERROR_NONE) {
        error = device_start(&context.gamepad);
        if (error != ERROR_NONE) {
            device_remove(&context.gamepad);
        }
    }
    if (error != ERROR_NONE) {
        device_destruct(&context.gamepad);
    }
    return error;
}

} // namespace

extern "C" {

static void on_input_report(Device* device, uint8_t report_id, const uint8_t* data, size_t length) {
    handle_report(*get_context(device), report_id, data, length);
}

static error_t start_device(Device* device) {
    const uint8_t* descriptor;
    size_t descriptor_length;
    if (hid_get_report_descriptor(device, &descriptor, &descriptor_length) != ERROR_NONE) {
        LOG_E(TAG, "%s has no report descriptor", device->name);
        return ERROR_NOT_SUPPORTED;
    }

    auto* context = tt::newObject<Xpad>();
    if (context == nullptr) {
        return ERROR_OUT_OF_MEMORY;
    }
    context->hid = device;
    mutex_construct(&context->mutex);

    const size_t field_count = hid_descriptor_parse(descriptor, descriptor_length, context->fields, MAX_FIELDS);
    if (field_count > MAX_FIELDS) {
        LOG_W(TAG, "%s has %u fields, using the first %u", device->name, (unsigned)field_count, (unsigned)MAX_FIELDS);
    }
    context->field_count = field_count < MAX_FIELDS ? field_count : MAX_FIELDS;
    for (size_t i = 0; i < context->field_count; i++) {
        const auto& field = context->fields[i];
        if (field.type == HID_REPORT_INPUT) {
            add_to_info(context->info, field);
        } else if (field.type == HID_REPORT_OUTPUT && field.usage_page == PAGE_PHYSICAL_INPUT_DEVICE) {
            context->rumble_report_id = field.report_id;
        }
    }
    device_set_driver_data(device, context);
    const error_t error = add_gamepad(*context);
    if (error != ERROR_NONE) {
        LOG_E(TAG, "Failed to add the gamepad of %s: %s", device->name, error_to_string(error));
        device_set_driver_data(device, nullptr);
        mutex_destruct(&context->mutex);
        tt::deleteObject(context);
        return error;
    }
    context->gamepad_added = true;
    return ERROR_NONE;
}

static error_t stop_device(Device* device) {
    auto* context = get_context(device);
    mutex_lock(&context->mutex);
    const GamepadState previous = context->state;
    context->state = GamepadState {};
    const GamepadState released = context->state;
    mutex_unlock(&context->mutex);
    gamepad_publish(&context->gamepad, &previous, &released);

    const error_t error = device_stop_remove_destruct(&context->gamepad);
    if (error != ERROR_NONE) {
        LOG_W(TAG, "Failed to remove %s: %s", context->gamepad_name, error_to_string(error));
        return error;
    }
    context->gamepad_added = false;
    device_set_driver_data(device, nullptr);
    mutex_destruct(&context->mutex);
    tt::deleteObject(context);
    return ERROR_NONE;
}

static const HidDriverApi HID_API = {
    .on_input_report = on_input_report,
};

// The Bluetooth LE models: 1708 (One S), 1797 (Elite Series 2) and 1914 (Series X|S)
Driver xpad_driver = {
    .name = "xpad",
    .compatible = (const char*[]) { "hid,045e:0b20", "hid,045e:0b22", "hid,045e:0b13", nullptr },
    .start_device = start_device,
    .stop_device = stop_device,
    .probe = nullptr,
    .api = &HID_API,
    .device_type = &HID_DEVICE_TYPE,
    .watch = nullptr,
    .internal = nullptr,
};

Driver xpad_gamepad_driver = {
    .name = "xpad_gamepad",
    .compatible = (const char*[]) { nullptr },
    .start_device = nullptr,
    .stop_device = nullptr,
    .probe = nullptr,
    .api = &GAMEPAD_API,
    .device_type = &GAMEPAD_TYPE,
    .watch = nullptr,
    .internal = nullptr,
};

} // extern "C"
