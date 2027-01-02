# SSH

An SSH client for the Tactility Terminal. It adds two commands, `ssh` and `ssh-keygen`, and talks to ordinary OpenSSH servers.

It is a new, small client. It does not contain OpenSSH code.

The protocol code is written for this app and has not had a security audit. The client is experimental, and `ssh` prints a warning about this on stderr each time it connects.
### IMPORTANT:
It is tested against OpenSSH, which shows that it works, **not that it is free of vulnerabilities**.

## Usage

Install the app, connect the device to Wi-Fi and open the Terminal.

```sh
ssh julie@192.168.1.20                 # interactive shell
ssh -p 2222 julie@nas.example.com      # other port
ssh julie@192.168.1.20 "df -h"         # run one command
ssh -i /sdcard/mykey julie@host        # log in with a specific key
```

- The first time you connect to a server, `ssh` shows the fingerprint of its host key and asks whether to trust it. If the key changes later, `ssh` refuses to connect.
- Type `~.` right after Enter to disconnect. Type `~~` to send a `~` at the start of a line.
- Ctrl+C is sent to the server. While a one-shot command runs, Ctrl+C disconnects.
- Write a remote command as one quoted string with a space in it: `ssh host "cat notes.txt"`. The Tactility shell turns any argument without spaces that looks like a file name (`notes.txt`) into a local absolute path, quoted or not, so `ssh host cat notes.txt` would ask the server for the wrong file.

## Logging in with a key

1. **Turn on Wi-Fi first.** The ESP32's hardware random number generator only guarantees true random numbers while Wi-Fi or Bluetooth is on ([Espressif docs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/system/random.html)), so a key generated with both off could be guessable. Then run `ssh-keygen`. It prints a line that starts with `ssh-ed25519`.
2. Add that line to `~/.ssh/authorized_keys` on the server.

`ssh` offers this key first and asks for a password if the server doesn't accept it. `ssh-keygen -y` prints the line again, and `ssh-keygen -f <file>` uses another file.

Keys and `known_hosts` are stored in the app's user data directory (`julieff.ssh`).

## What is supported

| | |
|---|---|
| Key exchange | `curve25519-sha256`, with strict key exchange and server-initiated rekeying |
| Host keys | `ssh-ed25519` only |
| Cipher | `chacha20-poly1305@openssh.com` only |
| Login | ed25519 public key, keyboard-interactive, password |

Any OpenSSH server from 6.5 (2014) on supports these, unless its configuration turns them off or it has no ed25519 host key.

## Limitations

- No RSA or ECDSA keys, no scp or sftp, no port forwarding, no agent, no `~/.ssh/config`.
- IPv4 only.
- Passphrase-protected keys are not supported.
- On FAT storage, `ssh-keygen` replaces a key in two steps. If it is interrupted between them, the previous key is next to the key file as `<name>.old-<random>`.
- **Private keys are stored unencrypted.** Anyone who can read the device's storage or SD card can use them. Use a key that is only for this device.
- The remote terminal size is set when the session starts and doesn't follow later resizes.
- The protocol code is written for this app and has not had a security audit. It is tested against OpenSSH, which shows that it works, not that it is free of vulnerabilities.
- Needs SDK and firmware 0.12.0 or newer.

## Development

Build from this directory, with ESP-IDF activated:

```sh
../../tt app build
```

Tests run on the host, from this directory. They need:

- `tests/run.sh`: GCC (`gcc` and `g++`, with ASan and UBSan) and the OpenSSL development files (`libssl-dev`), on which the stand-ins for the SDK's crypto functions are built.
- `tests/interop_keygen.py`: the same, Python 3 and OpenSSH's `ssh-keygen` on `PATH`.
- `tests/interop_ssh.py`: all of the above, a host that can open a PTY and a running Docker daemon that your user can access. It builds an image, which pulls `debian:stable-slim` and installs `openssh-server`, so the first run needs internet access.

```sh
tests/run.sh                        # unit tests, with ASan and UBSan (gcc, g++)
python3 -B tests/interop_keygen.py  # ssh-keygen against OpenSSH's ssh-keygen
python3 -B tests/interop_ssh.py     # ssh against OpenSSH's sshd (needs Docker)
```

The interop tests compile the real sources for the host, with stand-ins for the SDK headers in `tests/host/`. `tests/host/fat_rename.c` is preloaded by `interop_keygen.py`, so that `rename()` behaves as it does on FAT.

## Third-party code

In `shared/third_party/`:

- [Monocypher](https://github.com/LoupVaillant/Monocypher) 4.0.2, revision `0d85f98c9d9b0227e42cf795cb527dff372b40a4`: `src/monocypher.{c,h}`, unmodified. BSD-2-Clause or CC0-1.0, see `monocypher/LICENCE.md`.
