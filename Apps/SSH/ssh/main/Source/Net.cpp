// SPDX-License-Identifier: GPL-3.0-or-later
#include "Net.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include <sys/select.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace ssh_app {

volatile sig_atomic_t hangupRequested = 0;

namespace {

constexpr uint32_t CONNECT_TIMEOUT_MS = 10000;
constexpr uint32_t WRITE_TIMEOUT_MS = 30000;
// A wait is split up, so that a hangup is noticed
constexpr uint32_t WAIT_SLICE_MS = 250;

bool waitFor(int fd, bool writing, uint32_t timeoutMs) {
    for (uint32_t waited = 0; waited < timeoutMs; waited += WAIT_SLICE_MS) {
        if (hangupRequested) return false;
        fd_set set;
        FD_ZERO(&set);
        FD_SET(fd, &set);
        timeval slice = { 0, static_cast<suseconds_t>(WAIT_SLICE_MS * 1000) };
        const int result = select(fd + 1, writing ? nullptr : &set, writing ? &set : nullptr, nullptr, &slice);
        if (result > 0) return true;
        if (result < 0 && errno != EINTR) return false;
    }
    return false;
}

}

Net::~Net() {
    if (socketFd >= 0) close(socketFd);
}

bool Net::connectTo(const char* host, uint16_t port) {
    hostent* entry = gethostbyname(host);
    if (entry == nullptr || entry->h_addrtype != AF_INET || entry->h_addr_list[0] == nullptr) {
        fprintf(stderr, "ssh: could not resolve hostname %s\n", host);
        return false;
    }
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    memcpy(&address.sin_addr, entry->h_addr_list[0], sizeof(address.sin_addr));

    socketFd = socket(AF_INET, SOCK_STREAM, 0);
    if (socketFd < 0) {
        fputs("ssh: could not create a socket\n", stderr);
        return false;
    }
    const int flags = fcntl(socketFd, F_GETFL, 0);
    fcntl(socketFd, F_SETFL, flags | O_NONBLOCK);
    bool connected = ::connect(socketFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    if (!connected && errno == EINPROGRESS && waitFor(socketFd, true, CONNECT_TIMEOUT_MS)) {
        sockaddr_in peer {};
        socklen_t peerSize = sizeof(peer);
        connected = getpeername(socketFd, reinterpret_cast<sockaddr*>(&peer), &peerSize) == 0;
    }
    if (!connected) {
        fprintf(stderr, "ssh: could not connect to %s port %u\n", host, static_cast<unsigned>(port));
        return false;
    }
    fcntl(socketFd, F_SETFL, flags);
    return true;
}

int Net::read(uint8_t* out, size_t size, uint32_t timeoutMs) {
    if (!waitFor(socketFd, false, timeoutMs)) return -1;
    const int count = static_cast<int>(recv(socketFd, out, size, 0));
    return count > 0 ? count : -1;
}

bool Net::write(const uint8_t* data, size_t size) {
    while (size > 0) {
        if (!waitFor(socketFd, true, WRITE_TIMEOUT_MS)) return false;
        const int count = static_cast<int>(send(socketFd, data, size, MSG_NOSIGNAL));
        if (count < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (count <= 0) return false;
        data += count;
        size -= static_cast<size_t>(count);
    }
    return true;
}

}
