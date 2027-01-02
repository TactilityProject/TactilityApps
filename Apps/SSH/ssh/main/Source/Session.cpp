// SPDX-License-Identifier: GPL-3.0-or-later
#include "Session.h"
#include "TerminalFilter.h"

#include <errno.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <termios.h>
#include <unistd.h>

namespace ssh_app {

namespace {

constexpr uint8_t MSG_GLOBAL_REQUEST = 80;
constexpr uint8_t MSG_REQUEST_FAILURE = 82;
constexpr uint8_t MSG_OPEN = 90;
constexpr uint8_t MSG_OPEN_CONFIRMATION = 91;
constexpr uint8_t MSG_OPEN_FAILURE = 92;
constexpr uint8_t MSG_WINDOW_ADJUST = 93;
constexpr uint8_t MSG_DATA = 94;
constexpr uint8_t MSG_EXTENDED_DATA = 95;
constexpr uint8_t MSG_EOF = 96;
constexpr uint8_t MSG_CLOSE = 97;
constexpr uint8_t MSG_CHANNEL_REQUEST = 98;
constexpr uint8_t MSG_CHANNEL_SUCCESS = 99;
constexpr uint8_t MSG_CHANNEL_FAILURE = 100;

constexpr uint32_t WINDOW_SIZE = 131072;
constexpr uint32_t MAX_DATA_SIZE = 16384;
constexpr uint32_t OPEN_TIMEOUT_MS = 30000;
constexpr int POLL_TIMEOUT_MS = 250;

bool writeAll(int fd, const uint8_t* data, size_t size) {
    while (size > 0) {
        const auto count = write(fd, data, size);
        if (count < 0 && errno == EINTR && !hangupRequested) continue;
        if (count <= 0) return false;
        data += count;
        size -= static_cast<size_t>(count);
    }
    return true;
}

class Channel {
    Transport& transport;
    const bool pty;
    uint32_t remoteId = 0;
    uint32_t remoteWindow = 0;
    uint32_t remoteMaxData = 0;
    uint32_t consumed = 0;
    bool eofSent = false;
    bool closed = false;
    int status = 255;
    int pendingReplies = 0;
    EscapeFilter escapes;
    LineFeedFilter lineFeeds;
    // Input that waits for window space
    Buffer pending;

    bool sendSimple(uint8_t type) {
        Buffer message;
        putByte(message, type);
        putU32(message, remoteId);
        return transport.send(message);
    }

    bool flushData() {
        while (pending.size() > 0 && remoteWindow > 0) {
            size_t count = pending.size() < remoteMaxData ? pending.size() : remoteMaxData;
            if (count > remoteWindow) count = remoteWindow;
            Buffer message;
            putByte(message, MSG_DATA);
            putU32(message, remoteId);
            putString(message, pending.data(), count);
            if (!transport.send(message)) return false;
            remoteWindow -= static_cast<uint32_t>(count);
            pending.consume(count);
        }
        return true;
    }

    bool sendData(const uint8_t* data, size_t size) {
        pending.append(data, size);
        return pending.ok() && flushData();
    }

    bool output(int fd, const uint8_t* data, size_t size) {
        if (pty) {
            Buffer filtered;
            lineFeeds.process(data, size, filtered);
            if (!filtered.ok() || !writeAll(fd, filtered.data(), filtered.size())) return false;
        } else if (!writeAll(fd, data, size)) {
            return false;
        }
        consumed += static_cast<uint32_t>(size);
        if (consumed >= WINDOW_SIZE / 2) {
            Buffer message;
            putByte(message, MSG_WINDOW_ADJUST);
            putU32(message, remoteId);
            putU32(message, consumed);
            consumed = 0;
            return transport.send(message);
        }
        return true;
    }

    bool onRequest(Reader& reader) {
        size_t size;
        const uint8_t* name = reader.string(&size);
        const bool wantReply = reader.byte() != 0;
        if (!reader.ok()) return false;
        if (size == 11 && memcmp(name, "exit-status", 11) == 0) {
            const uint32_t value = reader.u32();
            if (reader.ok()) status = static_cast<int>(value & 0xff);
        } else if (size == 11 && memcmp(name, "exit-signal", 11) == 0) {
            const uint8_t* signalName = reader.string(&size);
            char text[32];
            sanitize(signalName, reader.ok() ? size : 0, text, sizeof(text));
            fprintf(stderr, "Killed by signal %s.\n", text);
        }
        return !wantReply || sendSimple(MSG_CHANNEL_FAILURE);
    }

    bool request(const char* type, const Buffer& arguments) {
        Buffer message;
        putByte(message, MSG_CHANNEL_REQUEST);
        putU32(message, remoteId);
        putString(message, type);
        putByte(message, 1);
        message.append(arguments.data(), arguments.size());
        pendingReplies++;
        return arguments.ok() && transport.send(message);
    }

public:
    Channel(Transport& transport, bool pty) : transport(transport), pty(pty) {}

    bool isClosed() const { return closed; }
    int exitStatus() const { return status; }
    bool wantsInput() const { return !eofSent && !closed && remoteWindow > 0 && pending.size() == 0; }

    bool open(const char* command) {
        Buffer message;
        putByte(message, MSG_OPEN);
        putString(message, "session");
        putU32(message, 0);
        putU32(message, WINDOW_SIZE);
        putU32(message, MAX_DATA_SIZE);
        if (!transport.send(message)) return false;
        while (true) {
            if (!transport.receive(message, OPEN_TIMEOUT_MS)) return false;
            const uint8_t type = message.data()[0];
            if (type == MSG_OPEN_CONFIRMATION) break;
            if (type == MSG_OPEN_FAILURE) {
                fputs("ssh: the server refused to open a session\n", stderr);
                return false;
            }
            if (!handle(message)) return false;
        }
        Reader reader(message.data(), message.size());
        reader.byte();
        reader.u32();
        remoteId = reader.u32();
        remoteWindow = reader.u32();
        remoteMaxData = reader.u32();
        if (!reader.ok() || remoteMaxData == 0) return false;
        if (remoteMaxData > MAX_DATA_SIZE) remoteMaxData = MAX_DATA_SIZE;

        Buffer arguments;
        if (command != nullptr) {
            putString(arguments, command);
            return request("exec", arguments);
        }
        winsize size {};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0 || size.ws_col == 0 || size.ws_row == 0) {
            size.ws_col = 80;
            size.ws_row = 24;
        }
        putString(arguments, "xterm-256color");
        putU32(arguments, size.ws_col);
        putU32(arguments, size.ws_row);
        putU32(arguments, 0);
        putU32(arguments, 0);
        putString(arguments, "", 1);
        if (!request("pty-req", arguments)) return false;
        arguments.clear();
        return request("shell", arguments);
    }

    bool handle(const Buffer& message) {
        Reader reader(message.data(), message.size());
        const uint8_t type = reader.byte();
        switch (type) {
            case MSG_GLOBAL_REQUEST: {
                size_t size;
                reader.string(&size);
                if (reader.byte() == 0) return reader.ok();
                Buffer reply;
                putByte(reply, MSG_REQUEST_FAILURE);
                return transport.send(reply);
            }
            case MSG_OPEN: {
                size_t size;
                reader.string(&size);
                const uint32_t sender = reader.u32();
                Buffer reply;
                putByte(reply, MSG_OPEN_FAILURE);
                putU32(reply, sender);
                putU32(reply, 1); // administratively prohibited
                putString(reply, "");
                putString(reply, "");
                return reader.ok() && transport.send(reply);
            }
            case MSG_WINDOW_ADJUST: {
                reader.u32();
                const uint32_t added = reader.u32();
                remoteWindow = added > UINT32_MAX - remoteWindow ? UINT32_MAX : remoteWindow + added;
                return reader.ok() && flushData();
            }
            case MSG_DATA: {
                reader.u32();
                size_t size;
                const uint8_t* data = reader.string(&size);
                return reader.ok() && output(STDOUT_FILENO, data, size);
            }
            case MSG_EXTENDED_DATA: {
                reader.u32();
                reader.u32();
                size_t size;
                const uint8_t* data = reader.string(&size);
                return reader.ok() && output(STDERR_FILENO, data, size);
            }
            case MSG_CHANNEL_REQUEST:
                reader.u32();
                return onRequest(reader);
            case MSG_CHANNEL_SUCCESS:
                pendingReplies--;
                return true;
            case MSG_CHANNEL_FAILURE:
                fputs("ssh: the server refused to start the session\n", stderr);
                return false;
            case MSG_CLOSE:
                closed = true;
                return sendSimple(MSG_CLOSE);
            case MSG_EOF:
            default:
                return true;
        }
    }

    /** @return false when the session is over from this side */
    bool onInput() {
        uint8_t chunk[512];
        const size_t wanted = remoteWindow < sizeof(chunk) ? remoteWindow : sizeof(chunk);
        const auto count = read(STDIN_FILENO, chunk, wanted);
        if (count < 0) return errno == EINTR || errno == EAGAIN;
        if (count == 0) {
            if (pty) return false;
            eofSent = true;
            return sendSimple(MSG_EOF);
        }
        if (pty) {
            Buffer typed;
            const bool stay = escapes.process(chunk, static_cast<size_t>(count), typed);
            if (!stay) return false;
            return typed.ok() && sendData(typed.data(), typed.size());
        }
        // Without a pty the remote side can't be interrupted
        if (memchr(chunk, 0x03, static_cast<size_t>(count)) != nullptr) return false;
        return sendData(chunk, static_cast<size_t>(count));
    }
};

int loop(Transport& transport, Net& net, Channel& channel) {
    Buffer message;
    while (true) {
        while (true) {
            const Received result = transport.next(message);
            if (result == Received::Failed) return 255;
            if (result == Received::None) break;
            if (!channel.handle(message)) return 255;
            if (channel.isClosed()) return channel.exitStatus();
        }
        if (hangupRequested) return 255;

        pollfd fds[2] = {
            { net.fd(), POLLIN, 0 },
            { channel.wantsInput() ? STDIN_FILENO : -1, POLLIN, 0 }
        };
        const int ready = poll(fds, 2, POLL_TIMEOUT_MS);
        if (ready < 0 && errno != EINTR) return 255;
        if (ready <= 0) continue;
        if (fds[1].revents != 0 && !channel.onInput()) return 255;
        if (fds[0].revents != 0 && !transport.fill(1000)) return 255;
    }
}

}

int runSession(Transport& transport, Net& net, const char* command, const char* host) {
    const bool pty = command == nullptr;
    termios original {};
    bool restore = false;
    if (pty && tcgetattr(STDIN_FILENO, &original) == 0) {
        // Enter must reach the remote pty as CR
        termios raw = original;
        raw.c_iflag &= ~ICRNL;
        restore = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
    }

    Channel channel(transport, pty);
    int status = 255;
    if (channel.open(command)) status = loop(transport, net, channel);
    transport.disconnect();

    if (restore) tcsetattr(STDIN_FILENO, TCSANOW, &original);
    if (pty) printf("\nConnection to %s closed.\n", host);
    fflush(stdout);
    return status;
}

}
