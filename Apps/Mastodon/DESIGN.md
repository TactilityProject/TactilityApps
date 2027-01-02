# Mastodon design notes

Notes for changing the app. The user-facing behaviour is in `README.md`.

## Request flow

- Widgets only push actions (`pushAction()`). The app task applies them in `apply()` (`main/Source/Controller.cpp`) and queues a `Job`.
- The `Worker` runs `execute()` (`main/Source/Api.cpp`) off the LVGL thread. `handleResult()` applies the `ApiResult` under the LVGL lock and re-renders.
- A result carries the id it was asked for (`accountId`, `query`, `poll.id`). It is applied only while that id is still the one shown. Otherwise it is dropped, for example a profile result that arrives after the user left the profile.

## Posts exist in several copies

A post is held in the timeline, the pinned and profile lists, the search results, `App::opened` (the detail view) and each `NavEntry::opened` in the history.

- Every change to a post (favourite, boost, poll vote, pin) goes through `changeWhere()`, which updates all copies, including the history. Otherwise Back shows a stale post.
- A poll vote result resets the selection only when that poll is still the open one. The selection belongs to a poll id.

## Navigation

- `navigate()` saves the current view with its post and profile id before it switches. `returnView()` restores them and reloads the profile when it is a different one.
- Set `app->view` directly only for root transitions (sign-in, timeline reset, compose). Views reached from another view go through `navigate()`.
- Compose returns through `composeReturn`, not the history.
- `forgetAccountViews()` runs on sign-in, sign-out and a server change.

## Home timeline position

- `App::anchor` is the cursor id of the topmost visible home row. The list's scroll event updates it, `renderTimeline()` scrolls back to it, and `storePosition()` saves it from the app task.
- A home timeline loaded while no posts are shown resumes at the anchor: one request with `min_id` for the posts right above it and one with `max_id` for the page that starts with it. This works however many posts arrived since.
- The saved position belongs to a server origin and a client id, so another sign-in doesn't resume it.
- Before resuming, the worker reads the server's home marker (`/api/v1/markers`). The marker replaces the saved position when its `version` differs from the one last read, also when it moved back. A marker that can't be read is ignored. The marker is never written: the official Android app writes it but doesn't read it.
- A home timeline loaded while posts are shown (Refresh, the pop-up with a gap above the loaded posts) starts at the newest post.

## Pictures

- `MediaLoader` downloads and decodes on its own thread with its own HTTP client, without the token, so API jobs don't wait for pictures.
- Rendering only creates fixed-size `PictureSlot`s. `updateMedia()` on the app task decides what to load from the slots that exist, and `fillPictureSlots()` puts finished pictures into them without re-rendering, so scroll and focus stay.
- A photo is requested only for the opened post and only if `mediaAllowed()` says so. A batch that is no longer wanted is cancelled. Avatars are handed over once per batch, to get one e-paper refresh.
- LVGL images point into the pixels of a `Picture`. Pixels are freed only after the widgets that use them are deleted: `dropUnusedPictures()` runs after a render, and `freePictures()` after the window is removed.
- On monochrome and grayscale displays pictures are dithered to black and white at their display size. LVGL must not rescale them.

## Attaching photos

- Picking a file only adds a `DraftPhoto`. **Send** queues one `Operation::Upload` per photo without a media id, then the post with `media_ids[]`.
- A finished upload keeps its media id in the draft, so a failed post is retried without uploading again. An upload that the server processes asynchronously (202) is polled a bounded number of times.
- Photos and their descriptions are part of `draftFingerprint()`, and so of the `Idempotency-Key`.

## Limits

Each limit is enforced in the parser and stated in the README, so change both together.

- Timeline: 60 posts (`MAX_TIMELINE`). Profile posts: the same limit.
- Search: 10 accounts and 10 posts.
- Poll: 8 options. A vote can only name those options.
- Media: 4 attachments per post, shown or attached. 2 MB per downloaded picture, 4 MB per uploaded photo.

## API

- `OAUTH_SCOPE` lists the scopes. A token signed in before a scope was added answers 403. Add the operation to `needsNewScope()`, so that the error asks the user to sign in again.
- `field(key, value)` encodes the value only, not the key. A key such as `id[]` is sent as it is. The tests expect this.
- Ids in paths are checked with `validStatusId()` before a request is built.
- Parsers are transactional: on failure the outputs are left unchanged. The host tests check this.

## Tests

`tests/run.sh` covers the parsers and the request building with a mock HTTP client. The views and the LVGL code are only checked by building for the simulator and by running it.
