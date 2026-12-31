# App Framework

Apps are event-driven, C API (`app-module`, `<app/*.h>`), not a C++ class (Tactility ADR 0005). Each app has a `main(argc, argv)` entry point, like a C program's `main()`. Every app instance gets its own dedicated task.

- Lifecycle and inter-app communication go through `app_*()` and `app_event_*()` (`<app/event.h>`, `<app/start.h>`). The app's `main()` runs an event loop and handles `APP_EVENT_*` events.
- An app with a UI creates its window with the LVGL window manager (`<lvgl_window_manager/window_manager.h>`), see `lvgl.md`.
- Apps that hold a radio, port or audio device, or that show one set of data, set `app.N.singleInstance=true`. Apps that open a document or a session of their own don't. See "Single instance" in `docs/main/app-development/fundamentals.md` of TactilityDocs.
- Apps without a UI set `app.N.headless=true` in `manifest.properties`.
- Paths of the app's own data come from `<app/paths.h>` (e.g. `app_paths_get_user_data_directory()`).
