// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "Inbox.h"

using namespace auth;

static const char* const LINK = "otpauth://totp/%s?secret=MZXW6YTBOI";

static int send(Inbox& inbox, const char* name, size_t& dropped) {
    char link[96];
    snprintf(link, sizeof(link), LINK, name);
    return deliver(inbox, "", link, &dropped);
}

/** Copies of one account must not take the place of others. */
static void testDuplicates() {
    static Inbox inbox;
    size_t dropped = 0;
    for (size_t i = 0; i < ACCOUNT_MAX; i++) {
        // A repeated account counts as accepted, as it needs no second try
        assert(send(inbox, "a", dropped) == 1 && dropped == 0);
    }
    assert(inbox.count == 1);
    assert(send(inbox, "b", dropped) == 1 && dropped == 0);
    assert(inbox.count == 2 && strcmp(inbox.items[1].name, "b") == 0);
}

static void testFull() {
    static Inbox inbox;
    size_t dropped = 0;
    for (size_t i = 0; i < ACCOUNT_MAX; i++) {
        char name[8];
        snprintf(name, sizeof(name), "%zu", i);
        assert(send(inbox, name, dropped) == 1);
    }
    assert(send(inbox, "one-more", dropped) == 0 && dropped == 1);
    assert(send(inbox, "0", dropped) == 1 && dropped == 0);
    assert(inbox.count == ACCOUNT_MAX && inbox.dropped == 1);
}

int main() {
    testDuplicates();
    testFull();
    puts("InboxTests passed");
    return 0;
}
