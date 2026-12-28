# LVGL

User interfaces should scale well from small displays (about 2", 170x320, and 384x168 with the shortest side) to tablet size (7" or larger, up to 1280x720). Vertical and horizontal layouts are supported (Tactility ADR 0011).
Margins and padding are set in density-independent pixels with `LV_DPX()`, not in raw pixels.

- Any task must hold `lvgl_lock()` (`<lvgl/lvgl.h>`) before it touches LVGL objects, and release it with `lvgl_unlock()`.
- The window manager keeps one window per app instance. Only the topmost window has live widgets: covering a window deletes its widget tree, and the app builds it again when the window is shown (Tactility ADR 0008 and 0046).
- Open the window with `window_manager_open()` and build the widgets on the app's own task. After every wake-up of the main loop, call `window_manager_begin()`. When it returns true, build the widgets if `is_new` is set, update them, and call `window_manager_end()`. Don't use the functions with `create_widgets` callbacks (`window_manager_create()`, `window_manager_create_ext()`).
- The widgets are built from state in the app's context, never decide what happens next while building them. The app's stack (`app.N.stack.depth`) must be large enough to build them.
- Widget pointers an app keeps become dangling once its window is buried. Clear them in an `LV_EVENT_DELETE` callback on the root, and skip widget updates from timers and other code outside the loop while they're cleared.
- `system_bars_set_main_action()` (`<lvgl_window_manager/system_bars.h>`) sets one main action icon. `system_bars_set_page_button_callbacks()` and `system_bars_set_page_buttons_visible()` control the previous and next page buttons.

## Lists in cards

Every list item has a divider below it, so the last one lies on the border of the card that holds the list.
Call `lvgl_list_hide_last_divider()` (`lvgl/widgets/list.h`) on the list, or on the card when the items are its direct children, after the last item was added.

## No file operations on the LVGL thread

Code that runs on the LVGL thread must not do file operations (including reading or writing settings): LVGL event callbacks, timers, and anything under the LVGL lock, such as building the widgets (Tactility ADR 0007).

- Do the file work in the app's own task and keep the results in the app's context. The functions that build and update the widgets only show what's cached.
- Callbacks signal the app's task, e.g. with an event group bit.
- The same applies to calls that block on a service.

## Keyboard navigation

See Tactility ADR 0010.

- Put groups of related focusable widgets (pills/chips, rows of buttons, toggle tiles) in a grid navigation container with `lvgl_grid_navigation_add()` (`lvgl/grid_navigation.h`). Only the container joins the input group: left/right moves within the group, up/down moves between its rows and leaves it from the first or last row.
- Never make checkable widgets (switches, checkable buttons) direct input group members: LVGL toggles them on arrow keys. Grid navigation forwards only Enter to them.
- Move the focus automatically to where the user is likely to go next. E.g. in a form with only selection buttons (pills), focus the Next, Submit or OK button once a selection is made.

## Toolbars

Create the toolbar of an app with `window_manager_toolbar_create()` (`lvgl_window_manager/window_manager.h`): its close button closes the app.
Change the action and the icon of that button, e.g. to go back, with `lvgl_toolbar_set_nav_action()`.

## Headers with a close button

Apps that replace the toolbar with a custom header (close button, tabs, actions) must make every group of the header reachable with the arrow keys:

- A plain button ignores left and right. Put the close button in its own container with `lvgl_grid_navigation_add()`, next to the tabs and the actions, which are grid navigation groups too. Moving past the edge of a group moves the focus to the previous or next group.
- Call `lvgl_grid_navigation_focus_without_touch(container, closeButton)` after that. Without a touchscreen the close button is selected when the app starts, as `window_manager_toolbar_create()` does, so the user doesn't have to move the focus there first.
- Cards and other content that don't take input but are taller than the display must be focusable (clickable and click-focusable, in a grid navigation container), so the keys can scroll to them on small displays.
- The focus group only holds the content of the shown tab: remove the containers of hidden tabs from the group.

## Theming

See Tactility ADR 0009. Apps use the theme's values and never hard-code properties that the theme defines, such as colors and paddings.
