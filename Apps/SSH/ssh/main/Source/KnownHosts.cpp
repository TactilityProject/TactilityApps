// SPDX-License-Identifier: GPL-3.0-or-later
#include "KnownHosts.h"
#include "Keys.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

namespace ssh_app {

namespace {

/** "<id> ssh-ed25519 <base64>" without a line ending, NUL-terminated */
bool formatLine(const char* id, const uint8_t* keyBlob, size_t size, Buffer& out) {
    out.append(id, strlen(id));
    out.append(" ssh-ed25519 ", 13);
    base64Encode(keyBlob, size, out);
    out.append("", 1);
    return out.ok();
}

}

bool hostId(const char* host, uint16_t port, char* out, size_t outSize) {
    const int length = port == 22
        ? snprintf(out, outSize, "%s", host)
        : snprintf(out, outSize, "[%s]:%u", host, static_cast<unsigned>(port));
    return length > 0 && static_cast<size_t>(length) < outSize;
}

HostStatus checkHost(const char* path, const char* id, const uint8_t* keyBlob, size_t size) {
    struct stat info;
    if (stat(path, &info) != 0) return errno == ENOENT ? HostStatus::Unknown : HostStatus::Unreadable;
    if (!S_ISREG(info.st_mode)) return HostStatus::Unreadable;

    Buffer expected;
    if (!formatLine(id, keyBlob, size, expected)) return HostStatus::Unreadable;
    FILE* file = fopen(path, "r");
    if (file == nullptr) return HostStatus::Unreadable;

    const size_t idLength = strlen(id);
    HostStatus status = HostStatus::Unknown;
    char line[512];
    while (fgets(line, sizeof(line), file) != nullptr) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, id, idLength) != 0 || line[idLength] != ' ') continue;
        if (strcmp(line, reinterpret_cast<const char*>(expected.data())) == 0) {
            status = HostStatus::Known;
            break;
        }
        status = HostStatus::Changed;
    }
    if (ferror(file)) status = HostStatus::Unreadable;
    fclose(file);
    return status;
}

bool addHost(const char* path, const char* id, const uint8_t* keyBlob, size_t size) {
    Buffer line;
    if (!formatLine(id, keyBlob, size, line)) return false;
    FILE* file = fopen(path, "a+");
    if (file == nullptr) return false;
    const char* separator = "";
    if (fseek(file, -1, SEEK_END) == 0 && fgetc(file) != '\n') separator = "\n";
    // A write may not follow a read without a seek in between
    fseek(file, 0, SEEK_END);
    bool written = fprintf(file, "%s%s\n", separator, reinterpret_cast<const char*>(line.data())) > 0;
    written = fclose(file) == 0 && written;
    return written;
}

}
