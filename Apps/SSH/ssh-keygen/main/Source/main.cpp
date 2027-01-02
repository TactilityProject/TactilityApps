// SPDX-License-Identifier: GPL-3.0-or-later
#include "Console.h"
#include "Keys.h"
#include "Storage.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

extern "C" {
}

using namespace ssh_app;

namespace {

constexpr const char* COMMENT = "tactility";

int usage() {
    fputs("usage: ssh-keygen [-y] [-f keyfile]\n", stderr);
    return 1;
}

int printPublicKey(const char* path) {
    Buffer text;
    if (!readFile(path, 16384, text)) {
        fprintf(stderr, "ssh-keygen: cannot read %s\n", path);
        return 1;
    }
    KeyPair key {};
    switch (parsePrivateKey(reinterpret_cast<const char*>(text.data()), text.size(), key)) {
        case KeyParseResult::Ok:
            break;
        case KeyParseResult::Encrypted:
            fprintf(stderr, "ssh-keygen: %s is protected with a passphrase, which isn't supported\n", path);
            return 1;
        case KeyParseResult::Unsupported:
            fprintf(stderr, "ssh-keygen: %s is not an ed25519 key in OpenSSH format\n", path);
            return 1;
        case KeyParseResult::Invalid:
            fprintf(stderr, "ssh-keygen: %s is not a valid private key\n", path);
            return 1;
    }
    Buffer line;
    const bool formatted = publicKeyLine(key.publicKey, COMMENT, line);
    Buffer::wipe(&key, sizeof(key));
    if (!formatted) {
        fputs("ssh-keygen: out of memory\n", stderr);
        return 1;
    }
    fwrite(line.data(), 1, line.size(), stdout);
    return 0;
}

int generate(const char* path) {
    char publicPath[PATH_SIZE];
    if (static_cast<size_t>(snprintf(publicPath, sizeof(publicPath), "%s.pub", path)) >= sizeof(publicPath)) {
        fputs("ssh-keygen: path is too long\n", stderr);
        return 1;
    }
    struct stat info;
    if (stat(path, &info) == 0) {
        printf("%s already exists.\n", path);
        char answer[8];
        if (!readLine("Overwrite (y/n)? ", true, answer, sizeof(answer)) || strcmp(answer, "y") != 0) return 1;
    }

    KeyPair key {};
    uint8_t seed[32];
    uint32_t check;
    if (!randomBytes(seed, sizeof(seed)) || !randomBytes(reinterpret_cast<uint8_t*>(&check), sizeof(check))) {
        Buffer::wipe(seed, sizeof(seed));
        fputs("ssh-keygen: cannot generate random numbers\n", stderr);
        return 1;
    }
    keyPairFromSeed(seed, key);
    Buffer::wipe(seed, sizeof(seed));

    Buffer privateFile, publicFile;
    encodePrivateKey(key, COMMENT, check, privateFile);
    const bool formatted = publicKeyLine(key.publicKey, COMMENT, publicFile);
    Buffer::wipe(&key, sizeof(key));
    if (privateFile.size() == 0 || !privateFile.ok() || !formatted) {
        fputs("ssh-keygen: out of memory\n", stderr);
        return 1;
    }
    char stranded[PATH_SIZE];
    if (!writePrivateFile(path, privateFile, stranded) || !writeFile(publicPath, publicFile)) {
        fprintf(stderr, "ssh-keygen: cannot write %s\n", path);
        if (stranded[0] != '\0') fprintf(stderr, "ssh-keygen: the previous key was moved to %s\n", stranded);
        return 1;
    }
    printf("Created %s\n", path);
    fwrite(publicFile.data(), 1, publicFile.size(), stdout);
    return 0;
}

}

extern "C" int main(int argc, char* argv[]) {
    disableSignalKeys();
    const char* file = nullptr;
    bool printOnly = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-y") == 0) {
            printOnly = true;
        } else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            file = argv[++i];
        } else {
            return usage();
        }
    }
    char defaultPath[PATH_SIZE];
    if (file == nullptr) {
        if (!dataPath("id_ed25519", defaultPath)) {
            fputs("ssh-keygen: cannot find the data directory\n", stderr);
            return 1;
        }
        file = defaultPath;
    }
    const int result = printOnly ? printPublicKey(file) : generate(file);
    fflush(stdout);
    return result;
}
