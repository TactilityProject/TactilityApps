// SPDX-License-Identifier: GPL-3.0-or-later
#include "Auth.h"
#include "Console.h"
#include "TerminalFilter.h"

#include <crypt/curve25519.h>
#include <stdio.h>

namespace ssh_app {

namespace {

constexpr uint8_t MSG_SERVICE_REQUEST = 5;
constexpr uint8_t MSG_SERVICE_ACCEPT = 6;
constexpr uint8_t MSG_REQUEST = 50;
constexpr uint8_t MSG_FAILURE = 51;
constexpr uint8_t MSG_SUCCESS = 52;
constexpr uint8_t MSG_BANNER = 53;
// PASSWD_CHANGEREQ for password, INFO_REQUEST for keyboard-interactive
constexpr uint8_t MSG_METHOD_SPECIFIC = 60;
constexpr uint8_t MSG_INFO_RESPONSE = 61;

// Servers delay their answer to a wrong password
constexpr uint32_t REPLY_TIMEOUT_MS = 60000;
constexpr int MAX_PROMPTED_ATTEMPTS = 3;
constexpr uint32_t MAX_PROMPTS_PER_REQUEST = 8;

enum class Method {
    None,
    PublicKey,
    KeyboardInteractive,
    Password
};

void printServerText(const uint8_t* text, size_t size) {
    char clean[512];
    sanitize(text, size, clean, sizeof(clean));
    if (clean[0] == '\0') return;
    fputs(clean, stdout);
    if (clean[strlen(clean) - 1] != '\n') fputs("\n", stdout);
    fflush(stdout);
}

void startRequest(Buffer& out, const char* user, const char* method) {
    out.clear();
    putByte(out, MSG_REQUEST);
    putString(out, user);
    putString(out, "ssh-connection");
    putString(out, method);
}

bool sendPublicKey(Transport& transport, const char* user, const KeyPair& key) {
    Buffer blob, request, signedData, signature;
    publicKeyBlob(key.publicKey, blob);
    startRequest(request, user, "publickey");
    putByte(request, 1);
    putString(request, "ssh-ed25519");
    putString(request, blob.data(), blob.size());
    putString(signedData, transport.sessionId(), 32);
    signedData.append(request.data(), request.size());
    if (!blob.ok() || !request.ok() || !signedData.ok()) return false;
    uint8_t raw[64];
    crypt_ed25519_sign(key.secretKey, signedData.data(), signedData.size(), raw);
    putString(signature, "ssh-ed25519");
    putString(signature, raw, sizeof(raw));
    putString(request, signature.data(), signature.size());
    return transport.send(request);
}

bool sendPassword(Transport& transport, const char* user, const char* host) {
    char prompt[192], password[256];
    snprintf(prompt, sizeof(prompt), "%s@%s's password: ", user, host);
    if (!readLine(prompt, false, password, sizeof(password))) return false;
    Buffer request;
    startRequest(request, user, "password");
    putByte(request, 0);
    putString(request, password);
    Buffer::wipe(password, sizeof(password));
    return transport.send(request);
}

bool answerPrompts(Transport& transport, const Buffer& message) {
    Reader reader(message.data(), message.size());
    reader.byte();
    size_t size;
    const uint8_t* text = reader.string(&size);
    if (reader.ok()) printServerText(text, size);
    text = reader.string(&size);
    if (reader.ok()) printServerText(text, size);
    reader.string(&size);
    const uint32_t count = reader.u32();
    if (!reader.ok() || count > MAX_PROMPTS_PER_REQUEST) {
        fputs("ssh: the server sent an invalid login prompt\n", stderr);
        return false;
    }
    Buffer response;
    putByte(response, MSG_INFO_RESPONSE);
    putU32(response, count);
    for (uint32_t i = 0; i < count; i++) {
        text = reader.string(&size);
        const bool echo = reader.byte() != 0;
        if (!reader.ok()) {
            fputs("ssh: the server sent an invalid login prompt\n", stderr);
            return false;
        }
        char prompt[192], answer[256];
        sanitize(text, size, prompt, sizeof(prompt));
        if (!readLine(prompt, echo, answer, sizeof(answer))) return false;
        putString(response, answer);
        Buffer::wipe(answer, sizeof(answer));
    }
    return transport.send(response);
}

}

bool authenticate(Transport& transport, const char* user, const char* host, const KeyPair* key) {
    Buffer message;
    putByte(message, MSG_SERVICE_REQUEST);
    putString(message, "ssh-userauth");
    if (!transport.send(message) || !transport.receive(message, REPLY_TIMEOUT_MS)) return false;
    if (message.data()[0] != MSG_SERVICE_ACCEPT) {
        fputs("ssh: the server refused to start the login\n", stderr);
        return false;
    }

    startRequest(message, user, "none");
    if (!transport.send(message)) return false;
    Method current = Method::None;
    bool keyTried = false;
    int interactiveAttempts = 0;
    int passwordAttempts = 0;
    int infoRequests = 0;
    while (true) {
        if (!transport.receive(message, REPLY_TIMEOUT_MS)) return false;
        const uint8_t type = message.data()[0];
        if (type == MSG_SUCCESS) return true;
        if (type == MSG_BANNER) {
            Reader reader(message.data(), message.size());
            reader.byte();
            size_t size;
            const uint8_t* text = reader.string(&size);
            if (reader.ok()) printServerText(text, size);
            continue;
        }
        if (type == MSG_METHOD_SPECIFIC) {
            if (current == Method::KeyboardInteractive && ++infoRequests <= 16) {
                if (!answerPrompts(transport, message)) return false;
                continue;
            }
            fputs(current == Method::Password
                ? "ssh: the server wants the password to be changed, which isn't supported\n"
                : "ssh: the server sent an unexpected login message\n", stderr);
            return false;
        }
        if (type != MSG_FAILURE) {
            fputs("ssh: the server sent an unexpected message during the login\n", stderr);
            return false;
        }

        Reader reader(message.data(), message.size());
        reader.byte();
        size_t size;
        const uint8_t* methods = reader.string(&size);
        if (!reader.ok()) {
            fputs("ssh: the server sent an invalid login reply\n", stderr);
            return false;
        }
        if (current == Method::KeyboardInteractive || current == Method::Password) {
            fputs("Permission denied, please try again.\n", stderr);
        }
        if (key != nullptr && !keyTried && nameListContains(methods, size, "publickey")) {
            keyTried = true;
            current = Method::PublicKey;
            if (!sendPublicKey(transport, user, *key)) return false;
        } else if (interactiveAttempts < MAX_PROMPTED_ATTEMPTS && nameListContains(methods, size, "keyboard-interactive")) {
            interactiveAttempts++;
            current = Method::KeyboardInteractive;
            startRequest(message, user, "keyboard-interactive");
            putString(message, "");
            putString(message, "");
            if (!transport.send(message)) return false;
        } else if (passwordAttempts < MAX_PROMPTED_ATTEMPTS && nameListContains(methods, size, "password")) {
            passwordAttempts++;
            current = Method::Password;
            if (!sendPassword(transport, user, host)) return false;
        } else {
            char list[128];
            sanitize(methods, size, list, sizeof(list));
            fprintf(stderr, "ssh: permission denied (%s)\n", list);
            return false;
        }
    }
}

}
