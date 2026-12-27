# UI automation

Use the `automatron` command of the firmware to operate and check the UI of apps on a device or in the simulator (see `docs/main/app-development/ui-tests.md` of TactilityDocs). It finds widgets by type and text, so scripts don't depend on screen coordinates, and `dump` prints what is on the screen.

- Quick check: `tt shell "automatron -e 'start tactility.clock; wait settle; dump'"`.
- UI tests of an app are `.auto` scripts in `Apps/<App>/tests/`. They must leave the settings and data of the device as they were. Add one for a new app, and extend it when its UI changes.
- Run the tests of an app with `tt automatron Apps/<App>`, and those of all apps with `python Scripts/run-tests.py`.
- Use `tt screenshot` only for what a widget tree doesn't show, such as the layout and colors.
