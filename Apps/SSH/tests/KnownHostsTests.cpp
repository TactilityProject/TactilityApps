// SPDX-License-Identifier: GPL-3.0-or-later
#include "KnownHosts.h"
#include "Keys.h"
#include <cassert>
#include <cstdio>
#include <unistd.h>

using namespace ssh_app;

int main() {
    char id[128];
    assert(hostId("nas.local", 22, id, sizeof(id)) && strcmp(id, "nas.local") == 0);
    assert(hostId("nas.local", 2222, id, sizeof(id)) && strcmp(id, "[nas.local]:2222") == 0);
    assert(!hostId("nas.local", 2222, id, 8));

    char path[] = "/tmp/known_hosts_test_XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    remove(path);

    uint8_t first[32] = { 1 }, second[32] = { 2 };
    Buffer a, b;
    publicKeyBlob(first, a);
    publicKeyBlob(second, b);

    assert(checkHost(path, "nas.local", a.data(), a.size()) == HostStatus::Unknown);
    assert(addHost(path, "nas.local", a.data(), a.size()));
    assert(checkHost(path, "nas.local", a.data(), a.size()) == HostStatus::Known);
    assert(checkHost(path, "nas.local", b.data(), b.size()) == HostStatus::Changed);
    assert(checkHost(path, "nas.loca", a.data(), a.size()) == HostStatus::Unknown);
    assert(checkHost(path, "other", b.data(), b.size()) == HostStatus::Unknown);
    assert(addHost(path, "other", b.data(), b.size()));
    assert(checkHost(path, "other", b.data(), b.size()) == HostStatus::Known);
    assert(checkHost(path, "nas.local", a.data(), a.size()) == HostStatus::Known);

    // A file that exists but can't be read as one must not count as "no known hosts"
    assert(checkHost("/tmp", "nas.local", a.data(), a.size()) == HostStatus::Unreadable);

    // A last line without a line ending stays a record of its own
    FILE* file = fopen(path, "r+");
    assert(file != nullptr);
    assert(fseek(file, 0, SEEK_END) == 0);
    const long end = ftell(file);
    fclose(file);
    assert(truncate(path, end - 1) == 0);
    assert(addHost(path, "third", a.data(), a.size()));
    assert(checkHost(path, "other", b.data(), b.size()) == HostStatus::Known);
    assert(checkHost(path, "third", a.data(), a.size()) == HostStatus::Known);

    // stat() fails with ENOTDIR here
    char below[64];
    snprintf(below, sizeof(below), "%s/known_hosts", path);
    assert(checkHost(below, "nas.local", a.data(), a.size()) == HostStatus::Unreadable);

    remove(path);
    puts("KnownHostsTests passed");
}
