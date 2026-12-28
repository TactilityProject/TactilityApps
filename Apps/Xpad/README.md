# Xpad

A kernel module with a driver for the Xbox Wireless Controller over Bluetooth LE: models 1708 (One S), 1797 (Elite Series 2) and 1914 (Series X|S), with a firmware that supports Bluetooth LE.

The driver binds to the HID device of the controller (`hid,045e:0b13`, `hid,045e:0b20` and `hid,045e:0b22`) and adds a `GAMEPAD_TYPE` device with the standard layout:

- A, B, X and Y are the south, east, west and north buttons. View is Back, Menu is Start, the Xbox button is Guide and Share is Misc.
- The sticks, the triggers and the D-pad.
- Rumble of the two motors in the grips with `gamepad_set_rumble()`.

Pair the controller in the Bluetooth settings. Without this package, the generic HID driver of the firmware handles the controller, without rumble.

Xbox is a trademark of Microsoft. This driver is not made or endorsed by Microsoft.
