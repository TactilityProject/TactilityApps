// SPDX-License-Identifier: GPL-3.0-or-later
#include "Storage.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <app/paths.h>
#include <crypt/primitives.h>

namespace ssh_app {

bool dataPath(const char* name, char out[PATH_SIZE]) {
    char directory[PATH_SIZE];
    if (app_paths_get_user_data_directory("julieff.ssh", directory, sizeof(directory)) != ERROR_NONE) return false;
    for (char* p = directory + 1; *p != '\0'; p++) {
        if (*p != '/') continue;
        *p = '\0';
        mkdir(directory, 0755);
        *p = '/';
    }
    mkdir(directory, 0755);
    const int length = snprintf(out, PATH_SIZE, "%s/%s", directory, name);
    return length > 0 && static_cast<size_t>(length) < PATH_SIZE;
}

bool readFile(const char* path, size_t maxSize, Buffer& out) {
    FILE* file = fopen(path, "rb");
    if (file == nullptr) return false;
    char chunk[256];
    size_t count;
    while ((count = fread(chunk, 1, sizeof(chunk), file)) > 0 && out.size() + count <= maxSize) {
        out.append(chunk, count);
    }
    const bool complete = count == 0 && !ferror(file) && out.ok();
    fclose(file);
    Buffer::wipe(chunk, sizeof(chunk));
    return complete;
}

bool writeFile(const char* path, const Buffer& data) {
    FILE* file = fopen(path, "wb");
    if (file == nullptr) return false;
    bool written = fwrite(data.data(), 1, data.size(), file) == data.size();
    written = fclose(file) == 0 && written;
    return written;
}

namespace {

constexpr int NAME_ATTEMPTS = 8;

bool randomSibling(const char* path, const char* kind, char out[PATH_SIZE]) {
    uint32_t suffix;
    if (!randomBytes(reinterpret_cast<uint8_t*>(&suffix), sizeof(suffix))) return false;
    const int length = snprintf(out, PATH_SIZE, "%s.%s-%08lx", path, kind, static_cast<unsigned long>(suffix));
    return length > 0 && static_cast<size_t>(length) < PATH_SIZE;
}

/** @return a file descriptor of a new file next to `path`, or -1 */
int createTemporary(const char* path, char out[PATH_SIZE]) {
    for (int attempt = 0; attempt < NAME_ATTEMPTS; attempt++) {
        if (!randomSibling(path, "tmp", out)) return -1;
        const int fd = open(out, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    return -1;
}

bool unusedBackupPath(const char* path, char out[PATH_SIZE]) {
    for (int attempt = 0; attempt < NAME_ATTEMPTS; attempt++) {
        if (!randomSibling(path, "old", out)) return false;
        struct stat info;
        if (stat(out, &info) != 0) return errno == ENOENT;
    }
    return false;
}

}

bool writePrivateFile(const char* path, const Buffer& data, char stranded[PATH_SIZE]) {
    stranded[0] = '\0';
    struct stat info;
    if (stat(path, &info) == 0 ? !S_ISREG(info.st_mode) : errno != ENOENT) return false;

    char temporary[PATH_SIZE];
    const int fd = createTemporary(path, temporary);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < data.size()) {
        const auto count = write(fd, data.data() + done, data.size() - done);
        if (count <= 0) break;
        done += static_cast<size_t>(count);
    }
    const bool closed = close(fd) == 0;
    if (done != data.size() || !closed) {
        remove(temporary);
        return false;
    }
    if (rename(temporary, path) == 0) return true;

    // FAT doesn't rename onto an existing file
    char previous[PATH_SIZE];
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode) || !unusedBackupPath(path, previous) ||
        rename(path, previous) != 0) {
        remove(temporary);
        return false;
    }
    if (rename(temporary, path) != 0) {
        if (rename(previous, path) != 0) memcpy(stranded, previous, sizeof(previous));
        remove(temporary);
        return false;
    }
    remove(previous);
    return true;
}

bool randomBytes(uint8_t* out, size_t size) {
    return crypt_random(out, size) == ERROR_NONE;
}

}
