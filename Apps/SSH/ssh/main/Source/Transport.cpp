// SPDX-License-Identifier: GPL-3.0-or-later
#include "Transport.h"
#include "Storage.h"
#include "TerminalFilter.h"

#include <crypt/curve25519.h>
#include <crypt/primitives.h>
#include <stdio.h>

namespace ssh_app {

namespace {

constexpr uint8_t MSG_DISCONNECT = 1;
constexpr uint8_t MSG_IGNORE = 2;
constexpr uint8_t MSG_UNIMPLEMENTED = 3;
constexpr uint8_t MSG_DEBUG = 4;
constexpr uint8_t MSG_SERVICE_REQUEST = 5;
constexpr uint8_t MSG_SERVICE_ACCEPT = 6;
constexpr uint8_t MSG_EXT_INFO = 7;
constexpr uint8_t MSG_KEXINIT = 20;
constexpr uint8_t MSG_NEWKEYS = 21;
constexpr uint8_t MSG_KEX_ECDH_INIT = 30;
constexpr uint8_t MSG_KEX_ECDH_REPLY = 31;

constexpr const char* VERSION = "SSH-2.0-TactilitySSH_0.1";
constexpr const char* KEX = "curve25519-sha256,curve25519-sha256@libssh.org";
constexpr const char* KEX_INITIAL = "curve25519-sha256,curve25519-sha256@libssh.org,kex-strict-c-v00@openssh.com";
constexpr const char* HOST_KEY = "ssh-ed25519";
constexpr const char* CIPHER = "chacha20-poly1305@openssh.com";
// Not used with this cipher, but the lists must have a name in common
constexpr const char* MACS = "hmac-sha2-256";

constexpr uint32_t MAX_PACKET_LENGTH = 65536;
constexpr uint32_t HANDSHAKE_TIMEOUT_MS = 30000;
constexpr size_t MAX_VERSION_LINE = 1024;
constexpr int MAX_LINES_BEFORE_VERSION = 64;

/** RFC 4253 section 7.2, for a 64 byte key */
bool deriveKey(const Buffer& secret, const uint8_t hash[32], char letter, const uint8_t session[32], uint8_t out[64]) {
    Buffer input;
    input.append(secret.data(), secret.size());
    input.append(hash, 32);
    input.append(&letter, 1);
    input.append(session, 32);
    if (!input.ok() || crypt_sha256(input.data(), input.size(), out) != ERROR_NONE) return false;
    input.clear();
    input.append(secret.data(), secret.size());
    input.append(hash, 32);
    input.append(out, 32);
    return input.ok() && crypt_sha256(input.data(), input.size(), out + 32) == ERROR_NONE;
}

}

Transport::~Transport() {
    Buffer::wipe(&outCipher, sizeof(outCipher));
    Buffer::wipe(&inCipher, sizeof(inCipher));
    Buffer::wipe(ephemeral, sizeof(ephemeral));
    Buffer::wipe(nextInKey, sizeof(nextInKey));
}

bool Transport::fail(const char* reason) {
    if (!failed && !hangupRequested) fprintf(stderr, "ssh: %s\n", reason);
    failed = true;
    return false;
}

bool Transport::write(const uint8_t* payload, size_t size) {
    // The length field is part of the alignment only while packets are unencrypted
    const size_t aligned = size + 1 + (outEncrypted ? 0 : 4);
    size_t padding = 8 - aligned % 8;
    if (padding < 4) padding += 8;
    const size_t length = 1 + size + padding;

    Buffer packet;
    putU32(packet, static_cast<uint32_t>(length));
    putByte(packet, static_cast<uint8_t>(padding));
    packet.append(payload, size);
    uint8_t* pad = packet.extend(padding);
    if (pad == nullptr) return fail("out of memory");
    if (!randomBytes(pad, padding)) return fail("cannot generate random numbers");
    if (outEncrypted) {
        uint8_t* tag = packet.extend(Cipher::TAG_SIZE);
        if (tag == nullptr) return fail("out of memory");
        outCipher.seal(outSequence, packet.data(), 4 + length, tag);
    }
    outSequence++;
    if (!net.write(packet.data(), packet.size())) return fail("connection lost");
    return true;
}

Received Transport::readRaw(Buffer& payload) {
    if (input.size() < 4) return Received::None;
    uint32_t length;
    if (inEncrypted) {
        length = inCipher.decryptLength(inSequence, input.data());
    } else {
        Reader header(input.data(), 4);
        length = header.u32();
    }
    const size_t aligned = length + (inEncrypted ? 0 : 4);
    if (length < 8 || length > MAX_PACKET_LENGTH || aligned % 8 != 0) {
        fail("the server sent a packet with an invalid length");
        return Received::Failed;
    }
    const size_t total = 4 + length + (inEncrypted ? Cipher::TAG_SIZE : 0);
    if (input.size() < total) return Received::None;
    if (inEncrypted && !inCipher.open(inSequence, input.data(), 4 + length, input.data() + 4 + length)) {
        fail("a packet from the server failed its integrity check");
        return Received::Failed;
    }
    const uint8_t padding = input.data()[4];
    if (padding < 4 || padding + 2u > length) {
        fail("the server sent a packet with invalid padding");
        return Received::Failed;
    }
    payload.assign(input.data() + 5, length - 1 - padding);
    input.consume(total);
    inSequence++;
    if (!payload.ok()) {
        fail("out of memory");
        return Received::Failed;
    }
    return Received::Packet;
}

bool Transport::sendKexInit() {
    clientInit.clear();
    putByte(clientInit, MSG_KEXINIT);
    uint8_t* cookie = clientInit.extend(16);
    if (cookie == nullptr) return fail("out of memory");
    if (!randomBytes(cookie, 16)) return fail("cannot generate random numbers");
    putString(clientInit, initialKex ? KEX_INITIAL : KEX);
    putString(clientInit, HOST_KEY);
    putString(clientInit, CIPHER);
    putString(clientInit, CIPHER);
    putString(clientInit, MACS);
    putString(clientInit, MACS);
    putString(clientInit, "none");
    putString(clientInit, "none");
    putString(clientInit, "");
    putString(clientInit, "");
    putByte(clientInit, 0);
    putU32(clientInit, 0);
    if (!clientInit.ok()) return fail("out of memory");
    state = KexState::SentInit;
    return write(clientInit.data(), clientInit.size());
}

bool Transport::onKexInit(const Buffer& payload) {
    if (state == KexState::Idle && !sendKexInit()) return false;
    if (state != KexState::SentInit) return fail("the server restarted a key exchange that was still running");
    serverInit.assign(payload.data(), payload.size());

    Reader reader(payload.data(), payload.size());
    reader.raw(17);
    const uint8_t* lists[10];
    size_t sizes[10];
    for (int i = 0; i < 10; i++) lists[i] = reader.string(&sizes[i]);
    const bool guessFollows = reader.byte() != 0;
    reader.u32();
    if (!reader.ok() || !serverInit.ok()) return fail("the server sent an invalid key exchange message");

    if (initialKex) {
        strict = nameListContains(lists[0], sizes[0], "kex-strict-s-v00@openssh.com");
        if (strict && packetsBeforeInit != 0) return fail("the server sent messages before its key exchange message");
    }
    if (!nameListContains(lists[0], sizes[0], "curve25519-sha256") && !nameListContains(lists[0], sizes[0], "curve25519-sha256@libssh.org")) {
        return fail("the server doesn't support curve25519-sha256 key exchange");
    }
    if (!nameListContains(lists[1], sizes[1], HOST_KEY)) return fail("the server has no ed25519 host key, which is the only supported type");
    if (!nameListContains(lists[2], sizes[2], CIPHER) || !nameListContains(lists[3], sizes[3], CIPHER)) {
        return fail("the server doesn't support the chacha20-poly1305@openssh.com cipher");
    }
    if (!nameListContains(lists[6], sizes[6], "none") || !nameListContains(lists[7], sizes[7], "none")) {
        return fail("the server requires compression, which isn't supported");
    }
    if (guessFollows) {
        auto firstIs = [](const uint8_t* list, size_t size, const char* name) {
            const size_t length = strlen(name);
            return size >= length && memcmp(list, name, length) == 0 && (size == length || list[length] == ',');
        };
        skipGuess = !firstIs(lists[0], sizes[0], "curve25519-sha256") || !firstIs(lists[1], sizes[1], HOST_KEY);
    }

    if (!randomBytes(ephemeral, sizeof(ephemeral))) return fail("cannot generate random numbers");
    if (crypt_x25519_get_public_key(ephemeral, ephemeralPublic) != ERROR_NONE) return fail("cannot create the key exchange value");
    Buffer init;
    putByte(init, MSG_KEX_ECDH_INIT);
    putString(init, ephemeralPublic, 32);
    if (!init.ok()) return fail("out of memory");
    state = KexState::AwaitReply;
    return write(init.data(), init.size());
}

bool Transport::onKexReply(const Buffer& payload) {
    Reader reader(payload.data(), payload.size());
    reader.byte();
    size_t keySize, peerSize, signatureSize;
    const uint8_t* key = reader.string(&keySize);
    const uint8_t* peer = reader.string(&peerSize);
    const uint8_t* signatureBlob = reader.string(&signatureSize);
    if (!reader.ok() || peerSize != 32) return fail("the server sent an invalid key exchange reply");

    Reader keyReader(key, keySize);
    size_t publicSize = 0;
    const uint8_t* publicKey = keyReader.stringEquals("ssh-ed25519") ? keyReader.string(&publicSize) : nullptr;
    Reader signatureReader(signatureBlob, signatureSize);
    size_t rawSize = 0;
    const uint8_t* signature = signatureReader.stringEquals("ssh-ed25519") ? signatureReader.string(&rawSize) : nullptr;
    if (publicKey == nullptr || publicSize != 32 || signature == nullptr || rawSize != 64) {
        return fail("the server sent an invalid host key or signature");
    }

    uint8_t shared[32];
    const error_t exchanged = crypt_x25519_exchange(ephemeral, peer, shared);
    Buffer::wipe(ephemeral, sizeof(ephemeral));
    if (exchanged == ERROR_INVALID_ARGUMENT) return fail("the server sent an invalid key exchange value");
    if (exchanged != ERROR_NONE) return fail("the key exchange failed");
    Buffer secret;
    putMpint(secret, shared, sizeof(shared));
    Buffer::wipe(shared, sizeof(shared));

    Buffer exchange;
    putString(exchange, clientVersion.data(), clientVersion.size());
    putString(exchange, serverVersion.data(), serverVersion.size());
    putString(exchange, clientInit.data(), clientInit.size());
    putString(exchange, serverInit.data(), serverInit.size());
    putString(exchange, key, keySize);
    putString(exchange, ephemeralPublic, 32);
    putString(exchange, peer, 32);
    exchange.append(secret.data(), secret.size());
    if (!secret.ok() || !exchange.ok()) return fail("out of memory");
    uint8_t hash[32];
    if (crypt_sha256(exchange.data(), exchange.size(), hash) != ERROR_NONE) return fail("cannot hash the key exchange");

    if (!crypt_ed25519_verify(publicKey, hash, sizeof(hash), signature)) return fail("the server's signature is invalid");
    if (initialKex) {
        hostKey.assign(key, keySize);
        if (!hostKey.ok()) return fail("out of memory");
        if (!verify(verifyContext, key, keySize)) {
            failed = true;
            return false;
        }
    } else if (hostKey.size() != keySize || memcmp(hostKey.data(), key, keySize) != 0) {
        return fail("the server changed its host key during the session");
    }

    if (!haveSession) {
        memcpy(session, hash, 32);
        haveSession = true;
    }
    uint8_t outKey[64];
    if (!deriveKey(secret, hash, 'C', session, outKey) || !deriveKey(secret, hash, 'D', session, nextInKey)) {
        Buffer::wipe(outKey, sizeof(outKey));
        return fail("cannot derive the session keys");
    }

    const uint8_t newKeys = MSG_NEWKEYS;
    const bool sent = write(&newKeys, 1);
    outCipher.setKey(outKey);
    Buffer::wipe(outKey, sizeof(outKey));
    outEncrypted = true;
    if (strict) outSequence = 0;
    state = KexState::AwaitNewKeys;
    return sent && flushHeld();
}

bool Transport::onNewKeys() {
    inCipher.setKey(nextInKey);
    Buffer::wipe(nextInKey, sizeof(nextInKey));
    inEncrypted = true;
    if (strict) inSequence = 0;
    state = KexState::Idle;
    initialKex = false;
    return true;
}

bool Transport::flushHeld() {
    Reader reader(held.data(), held.size());
    while (reader.remaining() > 0) {
        size_t size;
        const uint8_t* payload = reader.string(&size);
        if (!write(payload, size)) return false;
    }
    held.clear();
    return true;
}

bool Transport::send(const Buffer& payload) {
    if (failed) return false;
    if (!payload.ok() || payload.size() == 0) return fail("out of memory");
    const uint8_t type = payload.data()[0];
    const bool restricted = type >= 50 || type == MSG_SERVICE_REQUEST;
    if (restricted && (state == KexState::SentInit || state == KexState::AwaitReply)) {
        putString(held, payload.data(), payload.size());
        return held.ok() || fail("out of memory");
    }
    return write(payload.data(), payload.size());
}

Received Transport::next(Buffer& payload) {
    while (!failed) {
        const uint32_t sequence = inSequence;
        const Received result = readRaw(payload);
        if (result != Received::Packet) return result;
        if (payload.size() == 0) {
            fail("the server sent an empty packet");
            break;
        }
        const uint8_t type = payload.data()[0];
        if (type == MSG_DISCONNECT) {
            Reader reader(payload.data(), payload.size());
            reader.byte();
            reader.u32();
            size_t size;
            const uint8_t* text = reader.string(&size);
            char message[160];
            sanitize(text, reader.ok() ? size : 0, message, sizeof(message));
            char line[224];
            snprintf(line, sizeof(line), "disconnected by the server: %s", message);
            fail(line);
            break;
        }
        if (skipGuess && state == KexState::AwaitReply) {
            skipGuess = false;
            continue;
        }
        if (initialKex) {
            const bool expected = (state == KexState::SentInit && type == MSG_KEXINIT)
                || (state == KexState::AwaitReply && type == MSG_KEX_ECDH_REPLY)
                || (state == KexState::AwaitNewKeys && type == MSG_NEWKEYS);
            if (!expected) {
                const bool harmless = type == MSG_IGNORE || type == MSG_DEBUG || type == MSG_UNIMPLEMENTED;
                if (!harmless || strict) {
                    fail("the server sent an unexpected message during the key exchange");
                    break;
                }
                if (state == KexState::SentInit) packetsBeforeInit++;
                continue;
            }
        }
        switch (type) {
            case MSG_IGNORE:
            case MSG_DEBUG:
            case MSG_UNIMPLEMENTED:
            case MSG_EXT_INFO:
                continue;
            case MSG_KEXINIT:
                if (!onKexInit(payload)) return Received::Failed;
                continue;
            case MSG_KEX_ECDH_REPLY:
                if (state != KexState::AwaitReply) {
                    fail("the server sent an unexpected key exchange reply");
                    return Received::Failed;
                }
                if (!onKexReply(payload)) return Received::Failed;
                continue;
            case MSG_NEWKEYS:
                if (state != KexState::AwaitNewKeys) {
                    fail("the server switched keys at an unexpected time");
                    return Received::Failed;
                }
                onNewKeys();
                continue;
            default:
                if (type == MSG_SERVICE_ACCEPT || type >= 50) return Received::Packet;
                {
                    Buffer reply;
                    putByte(reply, MSG_UNIMPLEMENTED);
                    putU32(reply, sequence);
                    if (!send(reply)) return Received::Failed;
                }
                continue;
        }
    }
    return Received::Failed;
}

bool Transport::fill(uint32_t timeoutMs) {
    uint8_t chunk[1024];
    const int count = net.read(chunk, sizeof(chunk), timeoutMs);
    if (count < 0) return fail("connection closed or timed out");
    input.append(chunk, static_cast<size_t>(count));
    return input.ok() || fail("out of memory");
}

bool Transport::receive(Buffer& payload, uint32_t timeoutMs) {
    while (true) {
        switch (next(payload)) {
            case Received::Packet:
                return true;
            case Received::Failed:
                return false;
            case Received::None:
                if (!fill(timeoutMs)) return false;
                break;
        }
    }
}

bool Transport::handshake() {
    clientVersion.append(VERSION, strlen(VERSION));
    Buffer line;
    line.append(VERSION, strlen(VERSION));
    line.append("\r\n", 2);
    if (!line.ok() || !net.write(line.data(), line.size())) return fail("connection lost");

    for (int lines = 0;;) {
        size_t end = 0;
        while (end < input.size() && input.data()[end] != '\n') end++;
        if (end == input.size()) {
            if (end > MAX_VERSION_LINE) return fail("this doesn't look like an SSH server");
            if (!fill(HANDSHAKE_TIMEOUT_MS)) return false;
            continue;
        }
        size_t length = end;
        if (length > 0 && input.data()[length - 1] == '\r') length--;
        const bool isVersion = length >= 4 && memcmp(input.data(), "SSH-", 4) == 0;
        if (isVersion) {
            serverVersion.assign(input.data(), length);
            input.consume(end + 1);
            break;
        }
        input.consume(end + 1);
        if (++lines > MAX_LINES_BEFORE_VERSION) return fail("this doesn't look like an SSH server");
    }
    const bool supported = serverVersion.size() >= 8
        && (memcmp(serverVersion.data(), "SSH-2.0-", 8) == 0 || (serverVersion.size() >= 9 && memcmp(serverVersion.data(), "SSH-1.99-", 9) == 0));
    if (!supported) return fail("the server doesn't speak SSH protocol 2");

    if (!sendKexInit()) return false;
    Buffer payload;
    while (initialKex) {
        switch (next(payload)) {
            case Received::Packet:
                return fail("the server sent an unexpected message during the key exchange");
            case Received::Failed:
                return false;
            case Received::None:
                if (initialKex && !fill(HANDSHAKE_TIMEOUT_MS)) return false;
                break;
        }
    }
    return true;
}

void Transport::disconnect() {
    if (failed || initialKex) return;
    Buffer message;
    putByte(message, MSG_DISCONNECT);
    putU32(message, 11); // by application
    putString(message, "");
    putString(message, "");
    write(message.data(), message.size());
}

}
