# Build System

Apps are built with `tt app build` against the Tactility SDK, with `tactility_component_register()` in `main/CMakeLists.txt`.

Apps get only the kernel and `app-module` by default. List every other SDK module that the app uses (including `lvgl-module`) in the `REQUIRES` of `tactility_component_register()` (Tactility ADR 0024).
