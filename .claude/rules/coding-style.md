# Coding Style

- **C code**: `lower_snake_case` for files, functions, variables. `UpperCamelCase` for types.
- **C++ code**: `UpperCamelCase` for files and types. `lowerCamelCase` for functions. `lower_snake_case` for namespaces.
- Start every source file with an SPDX license line, matching the app's license (e.g. `// SPDX-License-Identifier: GPL-3.0-or-later`).

Never throw exceptions — use return types for error handling (Tactility ADR 0006). Use `enum class` over plain `enum` when writing C++ code.
Don't use `std::format`, `std::stringstream`, file streams, `<iostream>`, `<regex>`, `std::locale` or floating point `std::to_chars` (Tactility ADR 0006). Use `snprintf()` and the C file functions.
Do not add redundant null checks for parameters with an explicit non-null precondition.
Don't use deprecated functions, types or macros (SDK, LVGL, ESP-IDF). Use the replacement that the deprecation message names, e.g. `lv_obj_set_clickable(obj, false)` instead of `lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE)`. When touching code that uses them, replace them in the lines you change.

Code Comments (important!):

- Should be minimal, but must contain critical information.
- Must not contain interjections " - " or ";"
- Must not explain how code was before, or how it was changed.
- Must avoid explaining what was not implemented.
- Must not refer to designs of other subsystems.
