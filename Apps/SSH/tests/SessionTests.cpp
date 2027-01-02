// SPDX-License-Identifier: GPL-3.0-or-later
#include "Session.cpp"
#include <cassert>
#include <string>
#include <vector>

using namespace ssh_app;

// Stand-ins for the connection: what the channel sends is recorded
static std::vector<std::string>* sent = nullptr;
static constexpr uint32_t INITIAL_WINDOW = 1;

namespace ssh_app {

volatile sig_atomic_t hangupRequested = 0;
Net::~Net() {}
Transport::~Transport() {}
void Transport::disconnect() {}
bool Transport::fill(uint32_t) { return false; }
Received Transport::next(Buffer&) { return Received::None; }

bool Transport::send(const Buffer& payload) {
    if (payload.data()[0] == MSG_DATA) {
        Reader reader(payload.data(), payload.size());
        reader.byte();
        reader.u32();
        size_t size;
        const uint8_t* data = reader.string(&size);
        sent->emplace_back(reinterpret_cast<const char*>(data), size);
    }
    return true;
}

bool Transport::receive(Buffer& payload, uint32_t) {
    payload.clear();
    putByte(payload, MSG_OPEN_CONFIRMATION);
    putU32(payload, 0);
    putU32(payload, 0);
    putU32(payload, INITIAL_WINDOW);
    putU32(payload, 16384);
    return true;
}

}

int main() {
    std::vector<std::string> recorded;
    sent = &recorded;
    int fds[2];
    assert(pipe(fds) == 0);
    assert(dup2(fds[0], STDIN_FILENO) == STDIN_FILENO);
    auto type = [&fds](Channel& channel, const char* text) {
        assert(write(fds[1], text, strlen(text)) == static_cast<ssize_t>(strlen(text)));
        assert(channel.onInput());
    };

    Net net;
    Transport transport(net, nullptr, nullptr);
    Channel channel(transport, true);
    assert(channel.open(nullptr));

    // A held "~" and the byte after it are two bytes, one more than the window allows
    type(channel, "~");
    assert(recorded.empty() && channel.wantsInput());
    type(channel, "x");
    assert(recorded == std::vector<std::string>({"~"}));
    assert(!channel.wantsInput());

    Buffer adjust;
    putByte(adjust, MSG_WINDOW_ADJUST);
    putU32(adjust, 0);
    putU32(adjust, 5);
    assert(channel.handle(adjust));
    assert(recorded == std::vector<std::string>({"~", "x"}));
    assert(channel.wantsInput());

    puts("SessionTests passed");
}
