# Memory: Keep State Out of Internal RAM

See Tactility ADR 0003 and ADR 0017. Allocate state with external RAM as the desired capability. Without PSRAM it falls back to internal RAM automatically.

- Don't use file-scope or function-local `static` variables for state of more than ~64 bytes, or that hold buffers or containers.
- Bundle the state in a `struct` and allocate it with `memory_alloc_with_policy()` and `MEMORY_CAPABILITY_EXTERNAL` (`<tactility/memory.h>`).
  In C++ use `tt::newObject<T>()` and `tt::deleteObject()` (`<tactility/Memory.hpp>`). Check for `nullptr`.
- With a lifecycle (an app's `main()`): allocate on start, free on stop.
- Containers that live long use the `tt::std` replacements from the SDK: `tt::std::vector`, `tt::std::deque`, `tt::std::map` and `tt::std::string` (`<tactility/std/*.hpp>`). They prefer external RAM.
- Large buffers in functions with small stacks go on the heap. Don't share a static buffer between callers that can run at the same time.

Stays in internal RAM: `const` data (flash), DMA buffers, interrupt handler data, and code that runs with the flash cache off.
