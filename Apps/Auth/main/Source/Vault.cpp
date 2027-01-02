// SPDX-License-Identifier: GPL-3.0-or-later
#include "Vault.h"

#include <string.h>

#include <crypt/crypt.h>
#include <monocypher.h>

#include "Memory.h"

namespace auth {

namespace {

constexpr uint8_t MAGIC[] = { 'T', 'A', 'U', 'T', 1 };
constexpr uint32_t PASSES = 3;
constexpr uint32_t BLOCKS_MIN = 16;
constexpr uint32_t BLOCKS_MAX = 4096;
constexpr uint32_t PASSES_MAX = 10;
// Magic, block count, pass count and salt. It's authenticated with the accounts.
constexpr size_t HEADER_SIZE = sizeof(MAGIC) + 4 + 4 + 16;
constexpr size_t NONCE_AT = HEADER_SIZE;
constexpr size_t MAC_AT = NONCE_AT + 24;
constexpr size_t LENGTH_AT = MAC_AT + 16;
constexpr size_t BODY_AT = LENGTH_AT + 4;
constexpr size_t ENTRY_MAX = 8 + NAME_SIZE + SECRET_MAX;
constexpr size_t PLAIN_MAX = 2 + ACCOUNT_MAX * ENTRY_MAX;

static_assert(16 + 4 + BODY_AT + PLAIN_MAX + 16 <= VAULT_FILE_MAX);

void put32(uint8_t* out, uint32_t value) {
    for (int i = 0; i < 4; i++) out[i] = static_cast<uint8_t>(value >> (8 * i));
}

uint32_t get32(const uint8_t* in) {
    return static_cast<uint32_t>(in[0]) | static_cast<uint32_t>(in[1]) << 8 | static_cast<uint32_t>(in[2]) << 16 |
        static_cast<uint32_t>(in[3]) << 24;
}

/** @return false when the work memory can't be allocated */
bool deriveKey(const char* pin, const uint8_t salt[16], uint32_t blocks, uint32_t passes, uint8_t key[32]) {
    SecureBytes work(static_cast<size_t>(blocks) * 1024);
    if (work.data() == nullptr) return false;
    const crypto_argon2_config config = { CRYPTO_ARGON2_ID, blocks, passes, 1 };
    const crypto_argon2_inputs inputs = {
        reinterpret_cast<const uint8_t*>(pin), salt, static_cast<uint32_t>(strlen(pin)), 16
    };
    crypto_argon2(key, 32, work.data(), config, inputs, crypto_argon2_no_extras);
    return true;
}

void randomBytes(uint8_t* out, size_t size) {
    while (size > 0) {
        uint8_t block[16];
        crypt_generate_iv(block);
        const size_t count = size < sizeof(block) ? size : sizeof(block);
        memcpy(out, block, count);
        crypto_wipe(block, sizeof(block));
        out += count;
        size -= count;
    }
}

bool parseAccounts(const uint8_t* data, size_t size, Account* accounts, size_t& total) {
    if (size < 2) return false;
    const size_t count = data[0] | static_cast<size_t>(data[1]) << 8;
    if (count > ACCOUNT_MAX) return false;
    size_t at = 2;
    for (size_t i = 0; i < count; i++) {
        if (size - at < 8) return false;
        Account& account = accounts[i];
        account = Account();
        const uint8_t algorithm = data[at];
        account.digits = data[at + 1];
        account.period = get32(data + at + 2);
        const size_t nameLength = data[at + 6];
        const size_t secretLength = data[at + 7];
        at += 8;
        if (algorithm > 2 || account.digits < 6 || account.digits > 8 || account.period == 0 ||
            nameLength >= NAME_SIZE || secretLength == 0 || secretLength > SECRET_MAX ||
            size - at < nameLength + secretLength) {
            return false;
        }
        account.algorithm = static_cast<Algorithm>(algorithm);
        memcpy(account.name, data + at, nameLength);
        at += nameLength;
        memcpy(account.secret, data + at, secretLength);
        account.secretLength = static_cast<uint8_t>(secretLength);
        at += secretLength;
    }
    total = count;
    return at == size;
}

}

bool Vault::reserve() {
    if (accounts == nullptr) accounts = static_cast<Account*>(allocate(ACCOUNT_MAX * sizeof(Account)));
    if (accounts == nullptr) return false;
    for (size_t i = 0; i < ACCOUNT_MAX; i++) new (&accounts[i]) Account();
    total = 0;
    return true;
}

void Vault::lock() {
    if (accounts != nullptr) {
        crypto_wipe(accounts, ACCOUNT_MAX * sizeof(Account));
        release(accounts);
        accounts = nullptr;
    }
    total = 0;
    blocks = 0;
    passes = 0;
    crypto_wipe(key, sizeof(key));
    crypto_wipe(salt, sizeof(salt));
}

VaultResult Vault::create(const char* pin, uint32_t memoryBlocks) {
    lock();
    randomBytes(salt, sizeof(salt));
    uint32_t size = memoryBlocks > BLOCKS_MAX ? BLOCKS_MAX : memoryBlocks;
    while (size >= BLOCKS_MIN && !deriveKey(pin, salt, size, PASSES, key)) size /= 2;
    if (size < BLOCKS_MIN || !reserve()) {
        lock();
        return VaultResult::NoMemory;
    }
    blocks = size;
    passes = PASSES;
    return VaultResult::Ok;
}

VaultResult Vault::open(const char* pin, const uint8_t* file, size_t size) {
    lock();
    if (size < 32 || size > VAULT_FILE_MAX || (size - 16) % 16 != 0) return VaultResult::Damaged;
    SecureBytes plain(size - 16);
    if (plain.data() == nullptr) return VaultResult::NoMemory;
    if (crypt_decrypt(file, file + 16, plain.data(), plain.size()) != 0) return VaultResult::Damaged;

    const size_t length = get32(plain.data());
    if (length < BODY_AT || length > plain.size() - 4) return VaultResult::Damaged;
    const uint8_t* inner = plain.data() + 4;
    if (memcmp(inner, MAGIC, sizeof(MAGIC)) != 0) return VaultResult::Damaged;
    const uint32_t memoryBlocks = get32(inner + sizeof(MAGIC));
    const uint32_t passCount = get32(inner + sizeof(MAGIC) + 4);
    const size_t bodyLength = get32(inner + LENGTH_AT);
    if (memoryBlocks < BLOCKS_MIN || memoryBlocks > BLOCKS_MAX || passCount == 0 || passCount > PASSES_MAX ||
        bodyLength != length - BODY_AT) {
        return VaultResult::Damaged;
    }

    memcpy(salt, inner + HEADER_SIZE - 16, 16);
    SecureBytes body(bodyLength);
    if (body.data() == nullptr || !deriveKey(pin, salt, memoryBlocks, passCount, key) || !reserve()) {
        lock();
        return VaultResult::NoMemory;
    }
    if (crypto_aead_unlock(body.data(), inner + MAC_AT, key, inner + NONCE_AT, inner, HEADER_SIZE, inner + BODY_AT, bodyLength) != 0) {
        lock();
        return VaultResult::WrongPin;
    }
    if (!parseAccounts(body.data(), bodyLength, accounts, total)) {
        lock();
        return VaultResult::Damaged;
    }
    blocks = memoryBlocks;
    passes = passCount;
    return VaultResult::Ok;
}

bool Vault::seal(uint8_t* out, size_t& size) const {
    size = 0;
    if (!isUnlocked()) return false;
    SecureBytes body(PLAIN_MAX);
    // The length, the inner layer and the padding to the AES block size
    SecureBytes plain(VAULT_FILE_MAX - 16);
    if (body.data() == nullptr || plain.data() == nullptr) return false;

    body.data()[0] = static_cast<uint8_t>(total);
    body.data()[1] = static_cast<uint8_t>(total >> 8);
    size_t at = 2;
    for (size_t i = 0; i < total; i++) {
        const Account& account = accounts[i];
        const size_t nameLength = strnlen(account.name, NAME_SIZE - 1);
        uint8_t* entry = body.data() + at;
        entry[0] = static_cast<uint8_t>(account.algorithm);
        entry[1] = account.digits;
        put32(entry + 2, account.period);
        entry[6] = static_cast<uint8_t>(nameLength);
        entry[7] = account.secretLength;
        memcpy(entry + 8, account.name, nameLength);
        memcpy(entry + 8 + nameLength, account.secret, account.secretLength);
        at += 8 + nameLength + account.secretLength;
    }

    const size_t length = BODY_AT + at;
    const size_t padded = (4 + length + 15) / 16 * 16;
    randomBytes(plain.data(), padded);
    put32(plain.data(), static_cast<uint32_t>(length));
    uint8_t* inner = plain.data() + 4;
    memcpy(inner, MAGIC, sizeof(MAGIC));
    put32(inner + sizeof(MAGIC), blocks);
    put32(inner + sizeof(MAGIC) + 4, passes);
    memcpy(inner + HEADER_SIZE - 16, salt, 16);
    randomBytes(inner + NONCE_AT, 24);
    put32(inner + LENGTH_AT, static_cast<uint32_t>(at));
    crypto_aead_lock(inner + BODY_AT, inner + MAC_AT, key, inner + NONCE_AT, inner, HEADER_SIZE, body.data(), at);

    crypt_generate_iv(out);
    if (crypt_encrypt(out, plain.data(), out + 16, padded) != 0) return false;
    size = 16 + padded;
    return true;
}

AddResult Vault::add(const Account& account) {
    for (size_t i = 0; i < total; i++) {
        if (isSameAccount(accounts[i], account)) return AddResult::Duplicate;
    }
    if (!isUnlocked() || total == ACCOUNT_MAX) return AddResult::Full;
    accounts[total++] = account;
    return AddResult::Added;
}

void Vault::remove(size_t index) {
    if (index >= total) return;
    for (size_t i = index; i + 1 < total; i++) accounts[i] = accounts[i + 1];
    total--;
    crypto_wipe(&accounts[total], sizeof(Account));
}

void Vault::insert(size_t index, const Account& account) {
    if (!isUnlocked() || index > total || total == ACCOUNT_MAX) return;
    for (size_t i = total; i > index; i--) accounts[i] = accounts[i - 1];
    accounts[index] = account;
    total++;
}

}
