// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace auth {

enum class ReadResult { Ok, Missing, Failed };

/** Reads the file, or the copy that an interrupted writeFile() left beside it. */
ReadResult readFile(const char* path, uint8_t* out, size_t capacity, size_t& size);

/** Replaces the file without a moment where neither the old nor the new content is on disk. */
bool writeFile(const char* path, const uint8_t* data, size_t size);

}
