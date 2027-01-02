// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Account.h"

namespace auth {

constexpr size_t ACCOUNT_MAX = 100;
constexpr size_t PIN_MIN = 4;
constexpr size_t PIN_MAX = 64;
constexpr size_t VAULT_FILE_MAX = 32 * 1024;

enum class VaultResult { Ok, WrongPin, Damaged, NoMemory };
enum class AddResult { Added, Duplicate, Full };

/**
 * The accounts, encrypted with a key from the PIN and then with the key of the device.
 * The key is kept while unlocked, so saving doesn't derive it again.
 */
class Vault {
    Account* accounts = nullptr;
    size_t total = 0;
    uint8_t key[32] = {};
    uint8_t salt[16] = {};
    uint32_t blocks = 0;
    uint32_t passes = 0;

    bool reserve();

public:
    Vault() = default;
    ~Vault() { lock(); }
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    /** @param[in] memoryBlocks the Argon2 memory in KiB, halved while it can't be allocated */
    VaultResult create(const char* pin, uint32_t memoryBlocks);
    VaultResult open(const char* pin, const uint8_t* file, size_t size);
    /** Writes the encrypted file into out, which holds VAULT_FILE_MAX bytes. */
    bool seal(uint8_t* out, size_t& size) const;
    /** Wipes the key and the accounts. */
    void lock();

    bool isUnlocked() const { return accounts != nullptr; }
    size_t count() const { return total; }
    const Account& at(size_t index) const { return accounts[index]; }
    AddResult add(const Account& account);
    void remove(size_t index);
    /** Puts an account back at the position it was removed from. */
    void insert(size_t index, const Account& account);
};

}
