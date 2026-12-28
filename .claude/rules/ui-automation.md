# UI automation

Use Automatron (`Apps/Automatron`, see its `README.md`) to operate and check the UI of apps on a device or in the simulator. It finds widgets by type and text, so scripts don't depend on screen coordinates, and `dump` prints what is on the screen.

- Quick check: `tt shell "automatron -e 'start tactility.clock; wait settle; dump'"`.
- UI tests of an app are `.auto` scripts in `Apps/<App>/tests/`. They must leave the settings and data of the device as they were. Add one for a new app, and extend it when its UI changes.
- Use `tt screenshot` only for what a widget tree doesn't show, such as the layout and colors.
