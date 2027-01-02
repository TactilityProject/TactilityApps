// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Cipher.h"
#include "Net.h"
#include "Wire.h"

namespace ssh_app {

enum class Received {
    Packet,
    /** No complete packet is buffered */
    None,
    Failed
};

/**
 * The SSH transport layer: version exchange, binary packets and key exchange
 * (curve25519-sha256, ssh-ed25519, chacha20-poly1305@openssh.com, strict kex).
 * Transport messages, including a rekey that the server starts, are handled internally.
 */
class Transport {
public:
    /** Decides whether the server's host key is trusted. Called once, after its signature was verified. */
    using VerifyHostKey = bool (*)(void* context, const uint8_t* blob, size_t size);

    Transport(Net& net, VerifyHostKey verify, void* context) : net(net), verify(verify), verifyContext(context) {}
    ~Transport();

    /** Exchanges versions and runs the first key exchange. Prints the reason to stderr on failure. */
    bool handshake();
    /** Sends a message. During a key exchange it is held back until the new keys are in use. */
    bool send(const Buffer& payload);
    /** Takes the next message for the layers above from the buffered data */
    Received next(Buffer& payload);
    /** Reads more data from the connection into the buffer */
    bool fill(uint32_t timeoutMs);
    /** Waits for the next message for the layers above */
    bool receive(Buffer& payload, uint32_t timeoutMs);
    void disconnect();

    const uint8_t* sessionId() const { return session; }

private:
    enum class KexState {
        Idle,
        SentInit,
        AwaitReply,
        AwaitNewKeys
    };

    Net& net;
    VerifyHostKey verify;
    void* verifyContext;

    Buffer input;
    Buffer held;
    Buffer clientVersion, serverVersion;
    Buffer clientInit, serverInit;
    Buffer hostKey;
    Cipher outCipher, inCipher;
    bool outEncrypted = false, inEncrypted = false;
    uint32_t outSequence = 0, inSequence = 0;
    uint32_t packetsBeforeInit = 0;

    KexState state = KexState::Idle;
    bool initialKex = true;
    bool strict = false;
    bool skipGuess = false;
    bool failed = false;
    bool haveSession = false;
    uint8_t session[32] {};
    uint8_t ephemeral[32] {};
    uint8_t ephemeralPublic[32] {};
    uint8_t nextInKey[64] {};

    bool fail(const char* reason);
    bool write(const uint8_t* payload, size_t size);
    Received readRaw(Buffer& payload);
    bool sendKexInit();
    bool onKexInit(const Buffer& payload);
    bool onKexReply(const Buffer& payload);
    bool onNewKeys();
    bool flushHeld();
};

}
