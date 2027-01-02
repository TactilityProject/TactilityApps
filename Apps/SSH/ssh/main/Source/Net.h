// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <signal.h>
#include <stddef.h>
#include <stdint.h>

namespace ssh_app {

/** Set from the SIGHUP and SIGTERM handler. Blocking calls give up once it is set. */
extern volatile sig_atomic_t hangupRequested;

/** A TCP connection, closed by the destructor */
class Net {
    int socketFd = -1;

public:
    Net() = default;
    Net(const Net&) = delete;
    Net& operator=(const Net&) = delete;
    ~Net();

    /** Prints the reason to stderr on failure */
    bool connectTo(const char* host, uint16_t port);
    int fd() const { return socketFd; }
    /** @return the number of bytes read, or -1 on a timeout, a hangup or a closed connection */
    int read(uint8_t* out, size_t size, uint32_t timeoutMs);
    bool write(const uint8_t* data, size_t size);
};

}
