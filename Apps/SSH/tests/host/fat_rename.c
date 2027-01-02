// SPDX-License-Identifier: GPL-3.0-or-later
// Preloaded by the tests: rename() refuses an existing destination, as on FAT.
// With FAT_RENAME_FAIL_AFTER_FIRST set, every rename after the first successful one fails.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int rename(const char* from, const char* to) {
    static int succeeded = 0;
    if (succeeded && getenv("FAT_RENAME_FAIL_AFTER_FIRST") != NULL) {
        errno = EIO;
        return -1;
    }
    if (access(to, F_OK) == 0) {
        errno = EEXIST;
        return -1;
    }
    const int result = ((int (*)(const char*, const char*))dlsym(RTLD_NEXT, "rename"))(from, to);
    if (result == 0) succeeded = 1;
    return result;
}
