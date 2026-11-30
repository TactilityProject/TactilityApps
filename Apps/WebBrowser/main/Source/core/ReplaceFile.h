#pragma once

#include <cstdio>
#include <string>
#include <sys/stat.h>

namespace web {

/** Where the old file is while its replacement is put in place */
constexpr const char* REPLACED_SUFFIX = ".replaced";

/**
 * Moves @a temporary to @a target. FAT can't rename onto an existing file, so the old one moves aside until the
 * new one is in place, and moves back when that fails.
 */
inline bool replaceFile(const std::string& temporary, const std::string& target) {
    const std::string old = target + REPLACED_SUFFIX;
    struct stat info {};
    const bool existed = stat(target.c_str(), &info) == 0;
    if (existed) {
        remove(old.c_str());
        if (rename(target.c_str(), old.c_str()) != 0) return false;
    }
    if (rename(temporary.c_str(), target.c_str()) != 0) {
        if (existed) rename(old.c_str(), target.c_str());
        return false;
    }
    if (existed) remove(old.c_str());
    return true;
}

/** Restores the old file when a replacement was interrupted */
inline void recoverFile(const std::string& target) {
    struct stat info {};
    if (stat(target.c_str(), &info) != 0) rename((target + REPLACED_SUFFIX).c_str(), target.c_str());
}

}
