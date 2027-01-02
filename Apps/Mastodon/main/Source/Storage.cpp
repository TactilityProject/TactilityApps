// SPDX-License-Identifier: GPL-3.0-or-later
#include "Storage.h"
#include "Text.h"

#include <app/paths.h>
#include <tactility/error.h>

#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace mastodon {
namespace {

constexpr const char* APP_ID = "julieff.mastodon";
constexpr uint32_t MAX_FIELD = 1024;
constexpr char MAGIC[] = "MST1";
constexpr const char* CREDENTIALS_FILE = "credentials.dat";
constexpr const char* POSITION_FILE = "position.dat";

bool paths(std::string& path, std::string& temporary, bool create, const char* name = CREDENTIALS_FILE) {
    char directory[256];
    char file[256];
    if (app_paths_get_user_data_directory(APP_ID, directory, sizeof(directory)) != ERROR_NONE ||
        app_paths_get_user_data_path(APP_ID, name, file, sizeof(file)) != ERROR_NONE) return false;
    const std::string dir = directory;
    if (create) {
        for (size_t i = 1; i <= dir.size(); ++i) {
            if (i == dir.size() || dir[i] == '/') {
                if (mkdir(dir.substr(0, i).c_str(), 0700) != 0 && errno != EEXIST) return false;
            }
        }
    }
    path = file;
    temporary = path + ".tmp";
    return true;
}

/** @return whether the file is gone */
bool removeFile(const std::string& path) {
    return remove(path.c_str()) == 0 || errno == ENOENT;
}

bool writeField(FILE* file, const std::string& value) {
    if (value.empty() || value.size() > MAX_FIELD) return false;
    const auto length = static_cast<uint32_t>(value.size());
    const uint8_t bytes[] = {static_cast<uint8_t>(length >> 24), static_cast<uint8_t>(length >> 16),
                             static_cast<uint8_t>(length >> 8), static_cast<uint8_t>(length)};
    return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes) &&
           fwrite(value.data(), 1, value.size(), file) == value.size();
}

bool readField(FILE* file, std::string& value) {
    uint8_t bytes[4];
    if (fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) return false;
    const uint32_t length = static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 |
                            static_cast<uint32_t>(bytes[2]) << 8 | bytes[3];
    if (length == 0 || length > MAX_FIELD) return false;
    value.resize(length);
    return fread(&value[0], 1, length, file) == length && value.find('\0') == std::string::npos;
}

}

LoadResult loadCredentials(Credentials& credentials) {
    std::string path, temporary;
    if (!paths(path, temporary, false)) return LoadResult::Error;
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) return errno == ENOENT ? LoadResult::Missing : LoadResult::Error;
    char magic[sizeof(MAGIC) - 1];
    Credentials loaded;
    std::string normalized;
    const bool ok = fread(magic, 1, sizeof(magic), file) == sizeof(magic) &&
                    memcmp(magic, MAGIC, sizeof(magic)) == 0 && readField(file, loaded.origin) &&
                    readField(file, loaded.clientId) && readField(file, loaded.clientSecret) &&
                    readField(file, loaded.token) && fgetc(file) == EOF && !ferror(file) &&
                    serverOrigin(loaded.origin, normalized) && normalized == loaded.origin;
    const bool closed = fclose(file) == 0;
    if (!ok || !closed) return LoadResult::Error;
    credentials = std::move(loaded);
    return LoadResult::Loaded;
}

bool saveCredentials(const Credentials& credentials) {
    std::string path, temporary, normalized;
    if (!serverOrigin(credentials.origin, normalized) || normalized != credentials.origin ||
        !paths(path, temporary, true)) return false;
    // A leftover temporary file keeps its permissions when it is truncated, so it is created again with 0600
    remove(temporary.c_str());
    const int descriptor = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0) return false;
    close(descriptor);
    FILE* file = fopen(temporary.c_str(), "wb");
    if (file == nullptr) {
        remove(temporary.c_str());
        return false;
    }
    bool ok = fwrite(MAGIC, 1, sizeof(MAGIC) - 1, file) == sizeof(MAGIC) - 1 &&
              writeField(file, credentials.origin) && writeField(file, credentials.clientId) &&
              writeField(file, credentials.clientSecret) && writeField(file, credentials.token);
    if (ok) ok = fflush(file) == 0 && fsync(fileno(file)) == 0;
    if (fclose(file) != 0) ok = false;
    if (ok) ok = rename(temporary.c_str(), path.c_str()) == 0;
    if (!ok) remove(temporary.c_str());
    return ok;
}

bool loadPosition(const std::string& owner, std::string& id, std::string& seen, std::string& markerVersion) {
    std::string path, temporary;
    if (!paths(path, temporary, false, POSITION_FILE)) return false;
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    std::string savedOwner, savedId, savedSeen, savedVersion;
    bool ok = readField(file, savedOwner) && readField(file, savedId) && readField(file, savedSeen);
    if (ok) {
        const int next = fgetc(file);
        if (next != EOF) ok = ungetc(next, file) != EOF && readField(file, savedVersion) && fgetc(file) == EOF;
    }
    if (ferror(file)) ok = false;
    fclose(file);
    if (!ok || savedOwner != owner) return false;
    id = std::move(savedId);
    seen = std::move(savedSeen);
    markerVersion = std::move(savedVersion);
    return true;
}

bool savePosition(const std::string& owner, const std::string& id, const std::string& seen,
                  const std::string& markerVersion) {
    std::string path, temporary;
    if (!paths(path, temporary, true, POSITION_FILE)) return false;
    FILE* file = fopen(temporary.c_str(), "wb");
    if (file == nullptr) return false;
    bool ok = writeField(file, owner) && writeField(file, id) && writeField(file, seen) &&
              (markerVersion.empty() || writeField(file, markerVersion));
    if (ok) ok = fflush(file) == 0 && fsync(fileno(file)) == 0;
    if (fclose(file) != 0) ok = false;
    if (ok) ok = rename(temporary.c_str(), path.c_str()) == 0;
    if (!ok) remove(temporary.c_str());
    return ok;
}

bool removeCredentials() {
    bool removed = true;
    for (const char* name : {POSITION_FILE, CREDENTIALS_FILE}) {
        std::string path, temporary;
        if (!paths(path, temporary, false, name)) {
            removed = false;
            continue;
        }
        if (!removeFile(temporary)) removed = false;
        if (!removeFile(path)) removed = false;
    }
    return removed;
}

}
