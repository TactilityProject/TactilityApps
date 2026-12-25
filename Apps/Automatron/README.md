# Automatron

UI automation and UI tests for Tactility. The package holds two binaries.

- `automatron-module` is a kernel module with the automation functions: it starts and stops apps, finds widgets, presses them through a virtual touchscreen and keyboard, waits for the UI and runs scripts. Other apps use it through the API in `common/automatron.h`.
- `automatron` is a terminal command that runs scripts with the module.

## Command

```sh
automatron run [--keep-apps] <file>...  # run script files
automatron -e "<script>"                # run the arguments as a script
automatron dump [selector]              # print the widget tree
automatron close                        # close the apps with a window, except the launcher
```

`run` takes several files and patterns. `*` and `?` match in the file name (not in directories), the matches run in name order: `automatron run '/sdcard/tests/*.auto'`. The shell doesn't expand patterns, automatron does. Each file runs in its own session. Before each file, every running app with a window is closed except the oldest one (the launcher), so a test starts from the launcher, whatever an earlier test left open. `--keep-apps`, `-e` and `dump` leave the running apps alone. With more than one file, a `PASS`, `FAIL` or `ERROR` line follows every file, and a summary of files and checks ends the run.

From a computer: `tt shell 'automatron run /sdcard/test.auto'` or `tt shell "automatron -e 'start tactility.clock; wait settle; dump'"`.

Exit code: 0 when every check passed, 1 when a check failed, 2 when a script stopped on an error or a pattern matched no file. The last line of the output is `automatron result PASS`, `FAIL` or `ERROR`, as devices don't always pass on the exit code of an app.

## Scripts

One command per line, or several separated by `;`. `#` starts a comment.

- Arguments are separated by spaces. `"..."` is a text with `\"`, `\n` and `\uXXXX` escapes. `\uXXXX` also works in selectors, e.g. for symbol icons: `click button[text="\uE5D4"]`.
- A selector is one argument. Put it in single quotes when it contains spaces: `click 'list > "Wi-Fi"'`.
- Quoted parts inside a word stay in it: `click button[text="Save as"]`.

| Command | Description |
|---------|-------------|
| `timeout <ms>` | Default timeout of waits and actions (5000) |
| `start <app id> [arguments]` | Start an app |
| `stop <app id>` | Stop the most recent instance of an app |
| `wait app <app id> [ms]` | Wait until the app is shown |
| `wait running <app id> [ms]` | Wait until the app runs, shown or not (headless apps) |
| `wait stopped <app id> [ms]` | Wait until the app no longer runs |
| `wait settle [quiet ms] [ms]` | Wait until the topmost app and the visible widgets didn't change for `quiet ms` (300) |
| `wait <selector> [ms]` | Wait until a widget matches |
| `wait gone <selector> [ms]` | Wait until no widget matches |
| `sleep <ms>` | Pause |
| `click <selector>` | Press and release the first match |
| `longpress <selector>` | Press the first match for a second |
| `tap <x> <y>` | Press and release a point |
| `swipe <x1> <y1> <x2> <y2> [ms]` | Drag from one point to another (300 ms) |
| `type "text"` | Type text on the virtual keyboard (`\n` is Enter) |
| `key <name>` | Press `enter`, `esc`, `tab`, `backspace`, `delete`, `up`, `down`, `left`, `right`, `home`, `end`, `next`, `previous`, `space` or a character |
| `settext <selector> "text"` | Set the text of a textarea directly |
| `dump [selector]` | Print the widget tree, or the trees of the matches |
| `print <text>` | Print a message |
| `try <command> ...` | Run a command and ignore its error, e.g. `try click button[text="OK"]` for a dialog that may not show |
| `check exists <selector>` | At least one widget matches |
| `check missing <selector>` | No widget matches |
| `check count <selector> <n>` | Exactly `n` widgets match |
| `check checked <selector>` | The first match is checked (also `unchecked`) |
| `check text <selector> "text"` | The first match has this text |
| `check app <app id>` | The app is shown |
| `check running <app id>` | The app runs |
| `check stopped <app id>` | The app doesn't run |

Actions (`click`, `longpress`, `settext`) wait until the selector matches. A failed action stops the script with `ERROR file:line: reason`. A failed check prints `FAIL file:line: ...` and the script continues. The command prints `N passed, M failed` at the end.

Example: `examples/clock.auto`.

## Selectors

A selector finds widgets by type, text, state and hierarchy. Only visible widgets match, unless the step has `:any` or a `[visible]` filter.

```
button[text="Save"]                     button with the text "Save"
button[text="Save"][!disabled]          ... that is also enabled
"Wi-Fi"                                 widget whose own text is "Wi-Fi"
list > list_button:nth(2)               third matching item of each list
tabview button[text*="Disp"]            button containing "Disp", anywhere in a tabview
switch[checked], checkbox[checked]      checked switches and checkboxes
top button                              buttons on the top layer
```

- **Type**: the LVGL class name without `lv_`, e.g. `button`, `label`, `textarea`, `switch`, `checkbox`, `slider`, `dropdown`, `list_button`. A type also matches derived classes. `*` matches any type. `dump` shows the type of every widget.
- **Filters** in `[...]`, all must hold for the same widget (AND):
  - `[text="..."]` exact text, `[text*="..."]` contains. The text of a label, textarea, checkbox or dropdown is its own. A clickable widget without own text (a button) uses the text of its first child that has text.
  - `[checked]`, `[disabled]`, `[focused]`, `[clickable]`, `[visible]`.
  - `!` negates a filter: `[!checked]`, `[!text="OK"]`.
- **`"text"`** alone matches widgets whose own text is equal, e.g. the label inside a button. `click` presses the nearest clickable widget that contains it.
- **Hierarchy**: a space finds descendants, `>` finds direct children of the matches of the step before.
- **`:nth(n)`** keeps the n-th match (from 0) per parent context, after the filters. **`:index(n)`** matches the n-th child of its parent. **`:any`** includes hidden widgets.
- **`,`** separates alternatives (OR). The matches are merged in tree order.
- **Root**: `screen` (the active screen) or `top` (the top layer) at the start limits the search. Without it, both are searched.

Grammar:

```
selector   := path (',' path)*
path       := [root] step (combinator step)*
root       := 'screen' | 'top'
combinator := ' ' | '>'
step       := (type | '*' | quoted) filter* [':nth(' n ')'] [':index(' n ')'] [':any']
filter     := '[' ['!'] state ']' | '[' ['!'] 'text' ('=' | '*=') quoted ']'
```

Several matches: actions use the first in tree order.

## App tests

An app keeps its UI tests in its own folder, as `Apps/<App>/tests/*.auto` (they are not packaged). Every app that runs on the Linux simulator (`linux-x86_64`) has one. `automatron.py` runs tests on the device of `tt host`, one at a time, and prints a report with the details of every failure when finished. `automatron.sh`, `automatron.ps1` and `automatron.cmd` run it on Linux/macOS and Windows.

```sh
./automatron.sh                        # all tests
./automatron.sh Clock snake            # the tests of the Clock and Snake apps, by app folder or test name
./automatron.sh '../*/tests/*vi.auto'  # a pattern, or paths of other test files
./automatron.sh --install clock        # build and install Automatron and Clock first
./automatron.sh --list                 # show the selected tests
./automatron.sh --report report.txt    # also write the report to a file
```

`Scripts/run-tests.py` in the repository runs the tests of every app that supports the simulator on the simulator (`127.0.0.1`), and warns about such apps without tests. `--host` (or `--hostname`) and `--platform` select another device and platform. It takes the options of `automatron.py`, e.g. `python Scripts/run-tests.py --install`.

In continuous integration, nobody can confirm the fingerprint of the simulator or accept this computer on it. `--simulator <folder>` (the folder of the simulator, or its `data` folder) waits until the simulator is up, then sets up the trust through the files of both sides: the fingerprint of the simulator's `server.crt` goes into `~/.tactility/known_hosts`, and the client certificate of this computer into the simulator's `trusted_clients.txt`:

```sh
tt simulator &                                   # or a simulator of your own build
python Scripts/run-tests.py --simulator ~/.tactility/sdk/<version>/simulator-linux-x86_64 --install --report report.txt
```

The development server of a new simulator is off: `enableOnBoot=true` in `data/tactility/service/development-server/server.properties` of the simulator folder turns it on. `Scripts/ci-tests.sh` does all of this on Linux x86_64 with a virtual display (`xvfb-run`). GitHub Actions runs it in the Build job of `linux-x86_64`, after the apps were built (`test_command` of the App Publisher), so the tests install those builds.

Every test is pushed to `automatron-tests/` in the data directory of the device and run with `automatron run`. `--timeout` limits a test (120 s), `--verbose` prints the output of each test, `--host` and `--port` select another device. The exit code is the one of `automatron run`: 0, 1 when a check failed, 2 when a test stopped on an error.

The tests expect the default settings of the apps, as on a new simulator. Settings that a user changed on a device (e.g. a hidden toolbar in Satellite Tracker, other key bindings in Voidskim) can make a test fail.

Apps with a UI are started and stopped with `start` and `stop`. Apps without one (vi, compilers) are started from the Terminal by typing their command, and closed with keys too. The Terminal draws its text into a canvas, so its output can't be checked. These tests end the command line with `&& exit` instead: the Terminal only closes when every command succeeded. `type ""` creates the virtual keyboard without pressing a key, so it's found by the Terminal (once a second) before the first key.

## C API

```c
#include <automatron.h>

const struct AutomatronApi* api;
struct Module* module;
if (automatron_api_acquire(&api, &module)) {
    AutomatronSession* session;
    api->session_create(my_output, NULL, &session);
    api->app_start(session, "tactility.clock", 0, NULL);
    api->wait_settled(session, 300, 0);
    api->check(session, api->is_app_shown(session, "tactility.clock"), "clock is shown");
    api->click(session, "button[text=\"Connect to Wi-Fi\"]");
    api->run_script(session, "wait settle; check exists \"Wi-Fi\"", "inline");
    api->session_destroy(session);
    automatron_api_release(module);
}
```

Call the functions from an app task, never from the LVGL thread or while holding the LVGL lock. Functions that fail describe the reason in `get_last_error()`.

## Notes

- The firmware has no widget names (`LV_USE_OBJ_NAME` is off), so widgets are found by type, text and position in the tree.
- The class of a widget is read from the LVGL object itself, as the firmware doesn't export `lv_obj_get_class()`. The module must be built with the SDK of the firmware.
- The virtual touchscreen and keyboard are created on the first action that needs them. The touchscreen is removed when the session ends. The keyboard stays until the module stops, because some apps only look for keyboards when they start. While the touchscreen exists, apps behave as on a device with a touchscreen (for example, no initial keyboard focus). Pressing also counts as user activity for the screensaver.
- Actions and checks that need widgets wait until the UI runs, and fail with `the UI isn't running` after the timeout, e.g. while a fullscreen app uses the display. The `key` and `type` actions don't need the UI.
- `wait app` and `check app` use the topmost app. Headless apps (such as `automatron` itself) are never the topmost app. While a fullscreen app uses the display, the topmost app is the last app with a UI that started.
- `wait settle` times out on screens that keep changing what it compares: the topmost app, and the class, area, state, text and value (bar, slider, arc) of the visible widgets. Changes that are only drawn, such as a canvas or a widget with a custom draw callback, don't count, so it can return while those still change.
- Screenshots: use `tt screenshot`, or `Scripts/screenshots.py` for the screenshots of all apps.
