#pragma once

#include <cstddef>

namespace web {

/** Makes Lexbor allocate in external memory when the device has it, and counts what it uses. Safe to call again. */
void setupLexborMemory();

/** The bytes that Lexbor currently has allocated. Only one task may parse at a time. */
size_t lexborMemoryUsed();

}
