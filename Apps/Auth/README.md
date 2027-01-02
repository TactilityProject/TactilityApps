# Auth

Offline two-factor codes (TOTP) for Tactility, locked with a PIN. It works with sites that offer Google Authenticator or a similar app.

## Use

On first start, choose a PIN of at least 4 characters. It can't be recovered. The app warns there that it has no backup or export.

Add accounts with the **+** button:

- **Type it in**: a name and the secret key that the site shows under "can't scan the QR code?". This uses SHA1, 6 digits and 30 seconds, which is what nearly every site uses.
- **Scan QR code**: only on devices with a camera.
- **From phone or computer**: the device shows the address of a web page, as text and as a QR code. On that page, send a secret key, an `otpauth://` link or a picture of a QR code. It uses your Wi-Fi when connected. **Start hotspot** makes the device's own network instead.

To move accounts from Google Authenticator, use its **Transfer accounts** function and scan or upload the QR codes it shows, one by one. Before you delete an account there, check that both apps show the same code for it.

Select an account to delete it.

## Requirements

- The clock of the device must be right, or the codes are rejected. The app warns until the time has been synced over Wi-Fi or GPS since the device started. When the date is obviously unset, it shows no codes.
- Wi-Fi for the web page.
- SDK and firmware 0.12.0 or newer.

## Keep your recovery codes

- There is no backup or export. Keep the recovery codes of your sites.
- The stored accounts only open on the device that wrote them. Erasing the device's settings storage (NVS), for example by a full flash erase, loses them, even when they are on an SD card.
- A forgotten PIN loses them too.

## Security

- The accounts are encrypted with a key made from your PIN (Argon2id, XChaCha20-Poly1305), and then with the key of the device.
- Without ESP32 flash encryption, someone with the device in their hands can read the device key from flash. They then only have to guess the PIN, which is quick for a 4 digit one. Use a longer PIN if that matters.
- Wrong PINs don't lock or delay the app. Anyone holding the device can keep trying, so use a longer PIN if that matters.
- The app locks when you close it, not while it stays open.
- The web page only runs while its screen is open, its address is random, and it can only add accounts. It is plain HTTP: on a shared Wi-Fi, others may be able to read or change what you send. The hotspot is protected with a random password, so prefer it on a network you don't trust.
- In the simulator, the device key is a fixed value and the random numbers aren't suitable for secrets.

## Limits

- At most 100 accounts.
- Only time-based codes. Counter-based (HOTP) and Steam codes aren't supported.
- On displays without colours, the seconds count down in steps of 5.
- A picture of a QR code is scaled down to at most 640 pixels. When no code is found, crop the picture to the code.
- Devices without PSRAM use less memory for the PIN protection, which makes a PIN quicker to guess.

## Build and test

```sh
cd Apps/Auth
../../tt app build
tests/run.sh
```

The tests run on the host and need `gcc` and `g++` with the address and undefined behaviour sanitizers, and the OpenSSL development files (`libssl-dev`). They cover the codes (RFC 6238 vectors), Base32, the link formats, the queue of received accounts, the stored file and the QR decoding.

## Vendored code

In `main/third_party/`:

- [Monocypher](https://github.com/LoupVaillant/Monocypher) 4.0.2, revision `0d85f98c9d9b0227e42cf795cb527dff372b40a4`: `src/monocypher.{c,h}` and `src/optional/monocypher-ed25519.{c,h}`, unmodified. BSD-2-Clause or CC0-1.0, see `monocypher/LICENCE.md`.
- [quirc](https://github.com/dlbeer/quirc), revision `92ebeb5430247769c13c7836e6855fd75b75c850`: the files of `lib/`. ISC, see `quirc/LICENSE`. Local modifications:
  - Memory is allocated through `quirc_alloc.h`, so the app can prefer external RAM.
  - `quirc_decode()` and `quirc_flip()` keep their large buffers on the heap instead of the stack.
  - `rint()` is replaced in `identify.c`, because the firmware doesn't export it.
  - `pixels_setup()` counts a pixel at the threshold as dark, which matches the split that `otsu()` scores.
  - `quirc_extract()` rejects an index equal to the number of codes.
