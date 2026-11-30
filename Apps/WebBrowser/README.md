# Web Browser

A text-first web browser, in the spirit of lynx. It reads HTML and plain text and shows it with selectable links.
HTML is parsed by [Lexbor](https://github.com/lexbor/lexbor) (Apache 2.0), as the HTML standard describes.
Of CSS only the page colours are used. Simple forms work. There is no CSS, JavaScript or cookies. PNG and JPEG images are shown on devices with PSRAM and on PC;
elsewhere images are shown as their alternative text.

## Warning

The browser is an experiment. At start it explains the risk and asks to accept it, at most once a week.
Without a set clock it doesn't ask again once accepted.

## Use

The bar has: close, the address, back, forward and a menu (reload or stop, home, open link address, add bookmark,
manage bookmarks, downloads, clear cache, settings).

**Manage bookmarks** lists each name and address. Tap one to open it; long press it (or press Delete) to rename or
delete it. Bookmarks are saved in `bookmarks.txt` in the app's user data directory.

**Settings** has the zoom of pages (25% to 200% in steps of 25, by default 100%, or 75% on screens of 2.5:1 or wider; text is at least 6 px) and chooses the start page, which is also where Home goes: empty, built-in (`assets/start.html`) or a custom
address.

`file://` URLs show HTML and text files. Only a file can link to another file, never a web page.

Type a URL or search words (DuckDuckGo) in the address field and press Enter. "https://" is added when there is no
scheme.

| Input | Action |
|---|---|
| Next / previous focus, left / right | Select the next or previous link |
| Up / down, space | Scroll |
| Page buttons of the system bar | Scroll a screen up or down |
| Enter | Open the selected link |
| Backspace, Esc | Back |
| Touch | Drag to scroll, tap a link |

## Forms

Forms that are sent with GET or POST work, like search boxes and filters. A field is selected like a link, and edited in a
dialog: text (one line, also for large text areas) or a list of options. Checkboxes and radio buttons toggle. A form
without a button is sent when its text is entered.

The answer to a POST form isn't cached. Reload, and Back to an answer that is no longer in memory, ask before sending
the form again. A 301, 302 or 303 redirect continues with GET; a 307 or 308 sends the form again, but only to the same
site.

Forms with a password aren't sent, as signing in can't work without cookies. There are no file uploads
(`multipart/form-data`), and fields outside of a `<form>` or that need JavaScript don't work.

## Images

Images load after the text, each on a line of its own, scaled down to the width of the screen. Before decoding, the
memory that it takes is estimated from the header of the file; an image that doesn't fit keeps its description. On
ESP32 only PSRAM is used. GIF, SVG, WebP and `data:` images are not supported.

Decoding uses `core/stb_image.h` (public domain). Zoomed text is generated from `assets/fonts/AdwaitaSans.ttf`
(Adwaita Sans, SIL Open Font License).

## Ultra-wide screens

On screens of 2.5:1 or wider, the bar is a narrow column on the left: close, a ">..." button that opens the address
dialog, and at the bottom back and the menu. There is no forward button. The status line lies over the page.

## Downloads

A link to something that can't be shown (or that the server sends as an attachment) asks whether to download it.
Long press an image to save it. A file dialog then asks where, with the file's name filled in. Downloads run one at a time; browsing waits while one runs.

**Downloads** in the menu lists them with their progress. Tap one to cancel it, delete its file or remove it from the
list. **Clear history** removes the finished ones, and keeps their files. At most 10 finished downloads are listed.

## HTTPS

Certificates are verified with the certificate bundle of the device, or the system certificates on a PC.
A page with a certificate that can't be verified isn't loaded.

## Memory and cache

| | No PSRAM | PSRAM | PSRAM of 16 MB or more, and PC |
|---|---|---|---|
| Page text | 32 KB | 512 KB | 8 MB |
| Download | 256 KB | 2 MB | 32 MB |
| DOM tree while loading | 96 KB | half of PSRAM | 64 MB |
| Pages kept for back/forward | 0 | 3 | 20 |
| Cache on storage | 1 MB | 8 MB | 256 MB |
| Decoded images of a page | none | a quarter of PSRAM | 64 MB |

With Lexbor, an HTML page appears when it has loaded completely: it builds a DOM tree, which is then turned into the page text
and freed. The tree takes many times the size of the HTML, plus about 1 MB that Lexbor reserves at the start, so
showing web pages takes 1.5 MB of free PSRAM: without it, only
plain text is shown. A page that outgrows the limit is truncated. Plain text appears while it loads.

Responses are cached in the app's user data directory, following `Cache-Control`, `Expires`, `ETag` and
`Last-Modified`. Back and forward use the cache without asking the server. When there is no connection, an old copy
is shown as "Offline copy".

On ESP32 with PSRAM, page data and images are allocated in PSRAM (`core/Memory.h`). Use `web::String` and
`web::Vector` for anything that grows with a page: plain `std::string` and `std::vector` stay in internal memory
while they are smaller than 8 KB. All of Lexbor's allocations go to PSRAM too
(`core/LexborMemory.h`).

## Requirements

The `http_client_*` functions of Tactility's `http-module`, including `http_client_send()`.

## Development

Lexbor is a submodule: `git submodule update --init Libraries/Lexbor`. Only its `core`, `dom`, `html`, `tag` and `ns`
parts are built. Character sets are still decoded by `core/Charset.h` (UTF-8 and Latin-1).

`tests/run.sh` tests the parts in `main/Source/core` on a PC, with `tests/stubs` in place of Tactility. Set `SANITIZE=1` to use the address and
undefined behaviour sanitizers.
