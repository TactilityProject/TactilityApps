# Mastodon

A client for one Mastodon account, or for reading a server's public posts without an account.

## Features

- Home and public timelines, with refresh and "Load older posts" (up to 60 posts; refresh to start again from the newest)
- The home timeline remembers where you were reading. When you open the app again it shows that post, with newer posts above it and a **New posts** pop-up that takes you to the newest one. **Load newer posts** at the top loads more of them, 20 at a time. **Refresh** goes straight to the newest posts. When you open the app, it also picks up where you left off in the official Mastodon Android app (or any other app that saves its home position to your server). The Android app saves it when you leave its home feed. This works in that direction only: the Android app doesn't read the position back from the server, so reading on this device doesn't move it. The position on the device is deleted when you sign out.
- A post's details: author, who boosted it, date, visibility, and its full text
- Content warnings and the server's "warn" filters hide a post's text until you choose **Show post**; posts that a "hide" filter matches are left out
- Photos of a post load when you open the post, with their description below. Videos and GIFs show their preview picture. Media that is marked sensitive or matches a "blur" filter loads only after **Show media**, and media behind a content warning only after **Show post**.
- Profile pictures next to posts, on profiles and in search results
- New posts and replies, with an optional content warning and up to four photos from the device's storage, each with an optional description
- Favourite and unfavourite, boost and unboost
- Browse a server's public timeline without signing in, where the server allows it
- Search for accounts and posts (at most ten of each are shown), and open an account's profile with its pinned and newest posts
- Follow and unfollow, mute and unmute, block and unblock (blocking asks first)
- Vote in polls, and pin or unpin your own posts. Polls show at most eight options, and only those can be voted for. Voting needs a sign-in.

The timelines don't show photos: a post that has media is marked "Media". Video, animation and audio don't play. Polls show their options and votes. The app has no notifications, lists, bookmarks, direct messages or account settings. Emoji and characters that the device's font lacks aren't shown.

## Photos

- Pictures are downloaded from the address the server gives, which is often another host (a CDN or object storage). That host sees the device's IP address and which picture was loaded. The access token is never sent with these requests.
- JPEG and PNG can be shown. Other formats, such as WebP, show a message and the photo's description. So does a picture over 2 MB or one that needs more memory to decode than the device allows.
- On black-and-white displays such as e-paper, pictures are dithered.
- Attached photos must be JPEG or PNG files of at most 4 MB. They are sent as they are, without resizing, and uploaded when you press **Send**. If the post fails after a photo was uploaded, sending again doesn't upload that photo again. A post with photos and a content warning is marked sensitive.

## Sign in

1. Enter the server's address, for example `mastodon.social`, and press **Sign in**. Only HTTPS is used.
2. The app registers itself with the server as "Tactility Mastodon" and shows a QR code with the server's authorization page. The address is also shown under the code, in case the code can't be scanned or doesn't fit the screen.
3. Scan the code with a phone on the same Wi-Fi as the device, sign in there, and allow access.
4. The phone's browser returns to the device, which signs in by itself. The browser then shows a page saying that you can close it.

While it waits, the device listens on its Wi-Fi address at a free port (`http://<device>:<port>/callback`), which is the redirect URI it registers. It only accepts a request that carries the random `state` of this sign-in, and only the first one. It stops listening once the redirect arrived, when you leave the screen, or when the app closes.

**Typing the code instead.** If the phone can't reach the device, press **Type a code instead**. Scan the code again, and the server shows an authorization code to type into **Authorization code**. This happens without asking when:

- the device has no Wi-Fi address (as on the simulator),
- the server doesn't accept the local redirect URI,
- access wasn't allowed, or signing in with the redirect failed.

The phone can't reach the device when it is on another network or mobile data, or when the Wi-Fi keeps its devices apart, as guest networks often do. Mastodon allows plain-HTTP redirect URIs (`force_ssl_in_redirect_uri false`), but a server may be configured otherwise. Some browsers warn before opening a plain-HTTP page.

The authorization code travels from the phone to the device over plain HTTP on the local network. On its own it is of no use: exchanging it for a token also needs the PKCE verifier and the app's registration secret, which stay on the device.

The app asks for these permissions: reading your account, posts and follows, searching, writing posts, uploading photos, favouriting, voting, pinning posts, and changing who you follow, mute and block. A sign-in from before version 0.2 doesn't have the last ones: the app then asks you to sign out and sign in again to use search, profiles, follows, mutes, blocks and pins. A sign-in from before version 0.3 can't upload photos: sign out and sign in again to attach them. Sign-in uses PKCE (RFC 7636) with secure random numbers from `crypt-module` (the hardware random number generator on a device). Mastodon has supported PKCE since 4.3. Older servers ignore it, and then the code and the app's registration secret alone protect the exchange.

**The access token is stored unencrypted** in the app's data folder on the device, together with the server address and the app registration. Tactility's storage has no file permissions, so anyone who can read the device's storage or its SD card can use your account until you sign out or revoke the token. On the simulator, which uses the host's file system, the file is created readable only by its owner. The app shows this before you sign in. The token is never logged, and requests that carry it don't follow redirects, so it is only sent to the server you entered.

## Sign out

The settings button (gear icon) on the timeline opens the settings, which has your profile and the sign-out button. Signing out deletes the saved sign-in as soon as you confirm, then asks the server to revoke the token. If the server doesn't confirm the revocation (for example while offline), the app is still signed out on the device and tells you so. If the app closes before the revocation finishes, the token stays valid on the server. Revoke "Tactility Mastodon" under **Preferences → Account → Authorized apps** on the server's website to be sure.

## Posting

New posts get your account's default visibility. A reply mentions the author and the people the post mentions (without yourself) and keeps the post's content warning. Its visibility is your default, but never more public than the post you reply to. A reply to a direct message is direct, for example. The visibility is shown above the text.

A draft stays while the app is open, until the server confirms the post. When sending fails, the app says whether the post may have been published anyway (for example when the connection dropped after sending). It never sends again by itself. Check your profile before you send it again. Each draft is sent with an `Idempotency-Key`, so for an hour the server ignores a repeat of the same unchanged draft. An edited draft is a new post.

The counter under the text counts characters. The server counts links as 23 characters, so it may accept a longer post or reject one the counter allows.

## Errors

The app reports connection, certificate, rate-limit (HTTP 429), authorization (HTTP 401) and server errors, with the server's own message where it gives one. Some servers only show their public timeline to signed-in users, which the app explains. Requests time out after 10 seconds without an answer (60 seconds for a photo upload), and closing the app cancels the running request. Responses larger than 512 KiB are rejected.

## Requirements

- Wi-Fi with internet access, a phone on the same network for signing in without typing a code, and a server that runs the Mastodon API (Mastodon 4.0 or newer for filters)
- A Tactility firmware with the HTTP client and server (`http-module`), the Wi-Fi driver, the JSON reader (`json-stream-module`), `crypt-module`, the QR view (`lvgl_qr_*`) and, for attaching photos, the window manager's file dialog, which the 0.12.0 SDK has
- A keyboard for typing the server, the code and posts, either the device's own or Tactility's on-screen keyboard

The app is built for ESP32-S3, ESP32-P4, ESP32-S31 and the Linux simulator (x86-64 and AArch64). Plain ESP32 isn't supported, as timelines need more memory than it has without PSRAM. Signing in by scanning the QR code (with the redirect to the device) and signing out have been tried on a LilyGO T-Deck Max (ESP32-S3) with mstdn.social. Photos, profile pictures and photo uploads haven't been tried on a device or against a real server yet. The app has been built for esp32s3 and linux-x86_64; the other targets are left to CI.

## Build

See the repository's `CLAUDE.md` for the SDK and ESP-IDF setup. From the repository root:

```sh
./tt app build --path Apps/Mastodon --architecture esp32s3
./tt app build --path Apps/Mastodon --architecture linux-x86_64
```

The simulator SDK doesn't add the headers of `json-stream-module` by itself, so `main/CMakeLists.txt` adds them.

## Tests

`tests/run.sh` builds and runs host tests of PKCE, form encoding and server addresses, the HTML-to-text conversion, the checks of the browser's redirect (state, code and errors), timeline, media, account, poll, profile, relationship and search parsing (boosts, filters, malformed and oversized data), and the requests and failures of the API with a mock HTTP client (sign-in with and without the local redirect, pagination, photo uploads, uncertain posts, reply visibility), the dithering, and the handling of a failed random number generator. It needs a C++17 compiler and the downloaded Linux SDK (`~/.tactility/sdk/0.12.0-dev` by default; set `TACTILITY_SDK_PATH` and `TACTILITY_SDK_VERSION` to use another).
