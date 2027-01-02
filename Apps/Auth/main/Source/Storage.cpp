// SPDX-License-Identifier: GPL-3.0-or-later
#include "Storage.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

namespace auth {

namespace {

constexpr size_t PATH_SIZE = 256;

bool sibling(const char* path, const char* suffix, char out[PATH_SIZE]) {
    const int length = snprintf(out, PATH_SIZE, "%s.%s", path, suffix);
    return length > 0 && static_cast<size_t>(length) < PATH_SIZE;
}

ReadResult readExact(const char* path, uint8_t* out, size_t capacity, size_t& size) {
    size = 0;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? ReadResult::Missing : ReadResult::Failed;
    bool complete = false;
    while (true) {
        uint8_t extra;
        const bool full = size == capacity;
        const auto count = read(fd, full ? &extra : out + size, full ? 1 : capacity - size);
        if (count <= 0) {
            complete = count == 0;
            break;
        }
        if (full) break;
        size += static_cast<size_t>(count);
    }
    close(fd);
    return complete ? ReadResult::Ok : ReadResult::Failed;
}

}

ReadResult readFile(const char* path, uint8_t* out, size_t capacity, size_t& size) {
    const ReadResult result = readExact(path, out, capacity, size);
    if (result != ReadResult::Missing) return result;
    char previous[PATH_SIZE];
    if (!sibling(path, "old", previous)) return ReadResult::Failed;
    return readExact(previous, out, capacity, size);
}

bool writeFile(const char* path, const uint8_t* data, size_t size) {
    char next[PATH_SIZE];
    char previous[PATH_SIZE];
    if (!sibling(path, "new", next) || !sibling(path, "old", previous)) return false;

    const int fd = open(next, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < size) {
        const auto count = write(fd, data + done, size - done);
        if (count <= 0) break;
        done += static_cast<size_t>(count);
    }
    const bool synced = fsync(fd) == 0;
    const bool closed = close(fd) == 0;
    if (done != size || !synced || !closed) {
        remove(next);
        return false;
    }

    // FAT doesn't rename onto an existing file
    struct stat info;
    if (stat(path, &info) == 0) {
        remove(previous);
        if (rename(path, previous) != 0) {
            remove(next);
            return false;
        }
    }
    if (rename(next, path) != 0) return false;
    remove(previous);
    return true;
}

}
