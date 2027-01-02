// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ssh_app {

enum class HostStatus {
    Known,
    Unknown,
    Changed,
    Unreadable
};

/** "host" for port 22, "[host]:port" otherwise. @return false when it doesn't fit */
bool hostId(const char* host, uint16_t port, char* out, size_t outSize);
HostStatus checkHost(const char* path, const char* id, const uint8_t* keyBlob, size_t size);
bool addHost(const char* path, const char* id, const uint8_t* keyBlob, size_t size);

}
