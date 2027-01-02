#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds ssh-keygen for the host and checks its files against OpenSSH's ssh-keygen."""
import os, resource, signal, subprocess, sys, tempfile
from hostbuild import build

tmp = tempfile.mkdtemp()
binary = build("ssh-keygen", tmp)
home = os.path.join(tmp, "home", "nested")
env = {**os.environ, "SSH_TEST_HOME": home}
failures = 0

def run(args=(), stdin=b""):
    return subprocess.run([binary, *args], input=stdin, env=env, capture_output=True, timeout=20)

def check(name, ok, detail=""):
    global failures
    failures += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"  {detail}"))

key = os.path.join(home, "id_ed25519")
r = run()
check("creates the default key", r.returncode == 0 and os.path.isfile(key), r)
pub = open(key + ".pub", "rb").read() if os.path.isfile(key + ".pub") else b""
check("prints the public key", pub != b"" and pub in r.stdout, r)
def mode(path):
    return os.stat(path).st_mode & 0o777 if os.path.isfile(path) else None

check("the private key is only readable by its owner", mode(key) == 0o600, oct(mode(key) or 0))
if os.path.isfile(key):
    o = subprocess.run(["ssh-keygen", "-y", "-f", key], capture_output=True)
    check("OpenSSH reads the private key", o.returncode == 0 and o.stdout == pub, o)
before = open(key, "rb").read() if os.path.isfile(key) else b""
r = run(stdin=b"n\r")
check("declining keeps the existing key", r.returncode != 0 and open(key, "rb").read() == before, r)
r = run(stdin=b"")
check("closed stdin keeps the existing key", r.returncode != 0 and open(key, "rb").read() == before, r)
os.chmod(key, 0o644)
r = run(stdin=b"y\r")
check("confirming replaces the key", r.returncode == 0 and open(key, "rb").read() != before, r)
check("the replaced key is only readable by its owner", mode(key) == 0o600, oct(mode(key)))
check("no temporary files are left behind", sorted(os.listdir(home)) == ["id_ed25519", "id_ed25519.pub"], os.listdir(home))

# A file size limit makes the write fail partway
before = open(key, "rb").read()
def limited():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))
r = subprocess.run([binary], input=b"y\r", env={**env, "ASAN_OPTIONS": "detect_leaks=0"}, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=20, preexec_fn=limited)
check("a failed write is reported", r.returncode != 0 and b"cannot write" in r.stderr, r)
check("a failed write keeps the existing key", open(key, "rb").read() == before)
check("a failed write leaves no temporary file", sorted(os.listdir(home)) == ["id_ed25519", "id_ed25519.pub"], os.listdir(home))

other = os.path.join(tmp, "openssh_made")
subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "x", "-f", other], check=True)
r = run(["-y", "-f", other])
want = open(other + ".pub", "rb").read().split()[:2]
check("-y reads a key made by OpenSSH", r.returncode == 0 and r.stdout.split()[:2] == want, r)

locked = os.path.join(tmp, "locked")
subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "secret123", "-f", locked], check=True)
r = run(["-y", "-f", locked])
check("-y explains a passphrase-protected key", r.returncode != 0 and b"passphrase" in r.stderr, r)
r = run(["-y", "-f", os.path.join(tmp, "missing")])
check("-y reports a missing file", r.returncode != 0 and r.stderr != b"", r)

def contents(directory):
    return {n: open(os.path.join(directory, n), "rb").read() for n in os.listdir(directory)}

def fresh(name):
    directory = os.path.join(tmp, name)
    os.makedirs(directory)
    return directory, os.path.join(directory, "key")

directory, path = fresh("neighbours")
for suffix in (".tmp", ".old"):
    open(path + suffix, "wb").write(b"mine" + suffix.encode())
r = run(["-f", path])
check("creating a key leaves key.tmp and key.old alone", r.returncode == 0 and contents(directory).get("key.tmp") == b"mine.tmp" and contents(directory).get("key.old") == b"mine.old", contents(directory))
r = run(["-f", path], stdin=b"y\r")
check("replacing a key leaves key.tmp and key.old alone", r.returncode == 0 and contents(directory).get("key.tmp") == b"mine.tmp" and contents(directory).get("key.old") == b"mine.old", contents(directory))

directory, path = fresh("target-is-directory")
os.makedirs(path)
r = run(["-f", path], stdin=b"y\r")
check("a directory is not replaced by a key", r.returncode != 0 and os.path.isdir(path) and os.listdir(directory) == ["key"] and os.listdir(path) == [], (r, os.listdir(directory)))

shim = os.path.join(tmp, "fat_rename.so")
subprocess.run(["gcc", "-shared", "-fPIC", os.path.join(os.path.dirname(os.path.abspath(__file__)), "host", "fat_rename.c"), "-o", shim], check=True)
fat = {**env, "LD_PRELOAD": shim, "ASAN_OPTIONS": "verify_asan_link_order=0"}
def run_fat(path, extra={}):
    return subprocess.run([binary, "-f", path], input=b"y\r", env={**fat, **extra}, capture_output=True, timeout=20)

directory, path = fresh("fat")
run(["-f", path])
before = open(path, "rb").read()
r = run_fat(path)
check("FAT: a key is replaced", r.returncode == 0 and open(path, "rb").read() != before, r)
check("FAT: nothing else is left behind", sorted(os.listdir(directory)) == ["key", "key.pub"], os.listdir(directory))
check("FAT: the replaced key is only readable by its owner", mode(path) == 0o600)

original = open(path, "rb").read()
r = run_fat(path, {"FAT_RENAME_FAIL_AFTER_FIRST": "1"})
left = {n: data for n, data in contents(directory).items() if n != "key.pub"}
check("FAT: a failed restore is reported", r.returncode != 0, r)
check("FAT: a failed restore keeps the previous key in a backup", list(left.values()) == [original] and "key" not in left, left)
backup = next((os.path.join(directory, n) for n, data in left.items() if data == original), "")
check("FAT: a failed restore names the backup", backup != "" and backup.encode() in r.stderr, (backup, r.stderr))
run(["-f", path])
r = run_fat(path)
check("FAT: later replacements leave the backup alone", r.returncode == 0 and os.path.isfile(backup) and open(backup, "rb").read() == original, contents(directory))
sys.exit(bool(failures))
