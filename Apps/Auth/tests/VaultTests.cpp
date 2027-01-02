// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <crypt/crypt.h>
#include <monocypher.h>

#include "Import.h"
#include "Storage.h"
#include "Vault.h"

using namespace auth;

static Account account(const char* name) {
    Account result;
    assert(importSecret(name, "MZXW6YTBOI", result) == ImportResult::Ok);
    return result;
}

static void testVault() {
    static uint8_t file[VAULT_FILE_MAX];
    size_t size = 0;
    {
        Vault vault;
        assert(!vault.isUnlocked());
        assert(!vault.seal(file, size));
        assert(vault.create("1234", 16) == VaultResult::Ok);
        assert(vault.isUnlocked() && vault.count() == 0);
        Account first = account("first");
        first.algorithm = Algorithm::Sha512;
        first.digits = 8;
        first.period = 60;
        assert(vault.add(first) == AddResult::Added);
        assert(vault.add(first) == AddResult::Duplicate);
        assert(vault.add(account("second")) == AddResult::Added);
        assert(vault.seal(file, size));
        assert(size > 16 && size % 16 == 0);
        vault.lock();
        assert(!vault.isUnlocked() && vault.count() == 0);
    }

    Vault vault;
    assert(vault.open("1235", file, size) == VaultResult::WrongPin);
    assert(!vault.isUnlocked());
    assert(vault.open("1234", file, size) == VaultResult::Ok);
    assert(vault.count() == 2);
    assert(strcmp(vault.at(0).name, "first") == 0 && vault.at(0).algorithm == Algorithm::Sha512);
    assert(vault.at(0).digits == 8 && vault.at(0).period == 60);
    assert(vault.at(1).secretLength == 6 && memcmp(vault.at(1).secret, "foobar", 6) == 0);
    vault.remove(0);
    assert(vault.count() == 1 && strcmp(vault.at(0).name, "second") == 0);
    vault.remove(5);
    assert(vault.count() == 1);
    // Putting a removed account back keeps the order
    vault.insert(0, account("first"));
    assert(vault.count() == 2 && strcmp(vault.at(0).name, "first") == 0 && strcmp(vault.at(1).name, "second") == 0);
    vault.remove(1);
    vault.insert(1, account("second"));
    assert(vault.count() == 2 && strcmp(vault.at(1).name, "second") == 0);
    vault.insert(9, account("nowhere"));
    assert(vault.count() == 2);
    vault.remove(0);

    // Another device
    stubDeviceKey = 0x11;
    Vault other;
    assert(other.open("1234", file, size) == VaultResult::Damaged);
    stubDeviceKey = 0x5a;

    assert(other.open("1234", file, 0) == VaultResult::Damaged);
    assert(other.open("1234", file, size - 1) == VaultResult::Damaged);
    assert(other.open("1234", file, 16) == VaultResult::Damaged);
    static uint8_t tampered[VAULT_FILE_MAX];
    for (size_t i = 0; i < size; i += 7) {
        memcpy(tampered, file, size);
        tampered[i] ^= 0x80;
        const VaultResult result = other.open("1234", tampered, size);
        // Flips in the random padding are harmless
        if (result == VaultResult::Ok) other.lock();
        else assert(result == VaultResult::Damaged || result == VaultResult::WrongPin || result == VaultResult::NoMemory);
    }

    Vault full;
    assert(full.create("1234", 16) == VaultResult::Ok);
    for (size_t i = 0; i < ACCOUNT_MAX; i++) {
        char name[NAME_SIZE];
        memset(name, 'n', sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        snprintf(name, 8, "%06zu", i);
        name[6] = 'n';
        Account large = account(name);
        large.secretLength = SECRET_MAX;
        assert(full.add(large) == AddResult::Added);
    }
    assert(full.add(account("one more")) == AddResult::Full);
    assert(full.seal(file, size));
    assert(other.open("1234", file, size) == VaultResult::Ok && other.count() == ACCOUNT_MAX);
}

/** A file written with another pass count must stay readable after it's saved again. */
static void testOtherPasses() {
    static uint8_t file[VAULT_FILE_MAX];
    constexpr uint32_t BLOCKS = 16;
    constexpr uint32_t OTHER_PASSES = 2;
    // Length, magic, block count, pass count, salt, nonce, MAC, body length and an empty list
    uint8_t plain[80] = { 73 + 2 };
    uint8_t* inner = plain + 4;
    memcpy(inner, "TAUT\1", 5);
    inner[5] = BLOCKS;
    inner[9] = OTHER_PASSES;
    const uint8_t* salt = inner + 13;
    const uint8_t* nonce = inner + 29;
    uint8_t* mac = inner + 53;
    inner[69] = 2;
    uint8_t* body = inner + 73;

    static uint8_t work[BLOCKS * 1024];
    uint8_t key[32];
    crypto_argon2(key, 32, work, { CRYPTO_ARGON2_ID, BLOCKS, OTHER_PASSES, 1 },
                  { reinterpret_cast<const uint8_t*>("1234"), salt, 4, 16 }, crypto_argon2_no_extras);
    const uint8_t empty[2] = {};
    crypto_aead_lock(body, mac, key, nonce, inner, 29, empty, sizeof(empty));
    assert(crypt_encrypt(file, plain, file + 16, sizeof(plain)) == 0);

    Vault vault;
    size_t size = 16 + sizeof(plain);
    assert(vault.open("1234", file, size) == VaultResult::Ok);
    assert(vault.add(account("kept")) == AddResult::Added);
    assert(vault.seal(file, size));
    assert(vault.open("1234", file, size) == VaultResult::Ok && vault.count() == 1);
}

static void testStorage() {
    char directory[] = "/tmp/authtestXXXXXX";
    assert(mkdtemp(directory) != nullptr);
    char path[128], old[140];
    snprintf(path, sizeof(path), "%s/vault", directory);
    snprintf(old, sizeof(old), "%s.old", path);
    uint8_t buffer[16];
    size_t size = 0;
    assert(readFile(path, buffer, sizeof(buffer), size) == ReadResult::Missing);
    assert(writeFile(path, reinterpret_cast<const uint8_t*>("one"), 3));
    assert(writeFile(path, reinterpret_cast<const uint8_t*>("three"), 5));
    assert(readFile(path, buffer, sizeof(buffer), size) == ReadResult::Ok);
    assert(size == 5 && memcmp(buffer, "three", 5) == 0);
    assert(access(old, F_OK) != 0);
    // Interrupted between the two renames
    assert(rename(path, old) == 0);
    assert(readFile(path, buffer, sizeof(buffer), size) == ReadResult::Ok && size == 5);
    // The next write must keep that copy until the new file is in place
    assert(writeFile(path, reinterpret_cast<const uint8_t*>("four"), 4));
    assert(readFile(path, buffer, sizeof(buffer), size) == ReadResult::Ok && size == 4);
    // A file larger than the buffer is not mistaken for a missing one
    assert(readFile(path, buffer, 2, size) == ReadResult::Failed);
    remove(path);
    rmdir(directory);
}

int main() {
    testVault();
    testOtherPasses();
    testStorage();
    puts("VaultTests passed");
    return 0;
}
