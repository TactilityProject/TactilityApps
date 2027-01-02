// SPDX-License-Identifier: GPL-3.0-or-later
#include "Auth.h"
#include "Console.h"
#include "KnownHosts.h"
#include "Session.h"
#include "Storage.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

using namespace ssh_app;

namespace {

constexpr int EXIT_ERROR = 255;

struct Options {
    uint16_t port = 22;
    const char* keyFile = nullptr;
    char user[64] {};
    char host[128] {};
    Buffer command;
};

bool parseArguments(int argc, char* argv[], Options& options) {
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (i + 1 >= argc) return false;
        if (strcmp(argv[i], "-p") == 0) {
            char* end;
            const long port = strtol(argv[++i], &end, 10);
            if (*end != '\0' || port < 1 || port > 65535) return false;
            options.port = static_cast<uint16_t>(port);
        } else if (strcmp(argv[i], "-i") == 0) {
            options.keyFile = argv[++i];
        } else {
            return false;
        }
    }
    if (i >= argc) return false;
    // The destination can arrive with a directory prefix, as it looks like a file name
    const char* destination = argv[i++];
    if (const char* slash = strrchr(destination, '/')) destination = slash + 1;
    const char* at = strrchr(destination, '@');
    if (at == nullptr || at == destination || at[1] == '\0') return false;
    const size_t userLength = static_cast<size_t>(at - destination);
    if (userLength >= sizeof(options.user) || strlen(at + 1) >= sizeof(options.host)) return false;
    memcpy(options.user, destination, userLength);
    strcpy(options.host, at + 1);

    for (int first = i; i < argc; i++) {
        if (i != first) options.command.append(" ", 1);
        options.command.append(argv[i], strlen(argv[i]));
    }
    if (options.command.size() > 0) options.command.append("", 1);
    return options.command.ok();
}

/** @return false when the run must stop. `loaded` tells whether there is a key to offer. */
bool loadKey(const char* explicitPath, KeyPair& key, bool& loaded) {
    loaded = false;
    char defaultPath[PATH_SIZE];
    const char* path = explicitPath;
    if (path == nullptr) {
        if (!dataPath("id_ed25519", defaultPath)) return true;
        struct stat info;
        if (stat(defaultPath, &info) != 0) return true;
        path = defaultPath;
    }
    Buffer text;
    const char* problem = nullptr;
    if (!readFile(path, 16384, text)) {
        problem = "cannot read";
    } else {
        switch (parsePrivateKey(reinterpret_cast<const char*>(text.data()), text.size(), key)) {
            case KeyParseResult::Ok:
                loaded = true;
                return true;
            case KeyParseResult::Encrypted:
                problem = "passphrase-protected keys aren't supported:";
                break;
            case KeyParseResult::Unsupported:
                problem = "not an ed25519 key in OpenSSH format:";
                break;
            case KeyParseResult::Invalid:
                problem = "not a valid private key:";
                break;
        }
    }
    fprintf(stderr, "ssh: %s %s\n", problem, path);
    return explicitPath == nullptr;
}

bool verifyHostKey(void* context, const uint8_t* blob, size_t size) {
    const auto& options = *static_cast<const Options*>(context);
    char id[160], path[PATH_SIZE];
    if (!hostId(options.host, options.port, id, sizeof(id)) || !dataPath("known_hosts", path)) {
        fputs("ssh: cannot find the known_hosts file\n", stderr);
        return false;
    }
    char print[64];
    if (!fingerprint(blob, size, print)) {
        fputs("ssh: cannot calculate the host key fingerprint\n", stderr);
        return false;
    }
    switch (checkHost(path, id, blob, size)) {
        case HostStatus::Known:
            return true;
        case HostStatus::Unreadable:
            fprintf(stderr, "ssh: cannot read %s\n", path);
            return false;
        case HostStatus::Changed:
            fprintf(stderr,
                "WARNING: THE HOST KEY FOR %s HAS CHANGED!\n"
                "Someone could be intercepting the connection, or the server was reinstalled.\n"
                "It now sends: %s\n"
                "If that is expected, remove the line for %s from\n%s\n",
                id, print, id, path);
            return false;
        case HostStatus::Unknown:
            break;
    }
    printf("The authenticity of host '%s' can't be established.\nED25519 key fingerprint is %s\n", id, print);
    char answer[8];
    while (true) {
        if (!readLine("Continue connecting (yes/no)? ", true, answer, sizeof(answer)) || strcmp(answer, "no") == 0 || strcmp(answer, "n") == 0) return false;
        if (strcmp(answer, "yes") == 0 || strcmp(answer, "y") == 0) break;
        puts("Please type 'yes' or 'no'.");
    }
    if (!addHost(path, id, blob, size)) fprintf(stderr, "ssh: could not save the host key to %s\n", path);
    return true;
}

void onHangup(int) {
    hangupRequested = 1;
}

int run(int argc, char* argv[]) {
    Options options;
    if (!parseArguments(argc, argv, options)) {
        fputs("usage: ssh [-p port] [-i keyfile] user@host [command...]\n", stderr);
        return EXIT_ERROR;
    }
    fputs("ssh: warning: this client is experimental and has not had a security audit\n", stderr);
    KeyPair key {};
    bool haveKey;
    if (!loadKey(options.keyFile, key, haveKey)) return EXIT_ERROR;

    int status = EXIT_ERROR;
    Net net;
    if (net.connectTo(options.host, options.port)) {
        Transport transport(net, verifyHostKey, &options);
        if (transport.handshake() && authenticate(transport, options.user, options.host, haveKey ? &key : nullptr)) {
            Buffer::wipe(&key, sizeof(key));
            const char* command = options.command.size() > 0 ? reinterpret_cast<const char*>(options.command.data()) : nullptr;
            status = runSession(transport, net, command, options.host);
        }
    }
    Buffer::wipe(&key, sizeof(key));
    return status;
}

}

extern "C" int main(int argc, char* argv[]) {
    hangupRequested = 0;
    // Without a handler, these end the app before the socket is closed
    signal(SIGHUP, onHangup);
    signal(SIGTERM, onHangup);
    disableSignalKeys();
    const int status = run(argc, argv);
    fflush(stdout);
    return status;
}
