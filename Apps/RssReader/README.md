# RSS Reader

Reads RSS and Atom feeds as text.

## Use

- Tap the title ("All feeds") to show one feed, or to mark everything read.
- Refresh fetches the feeds that are shown. Cached articles stay readable without a connection.
- In an article, the page buttons of the system bars scroll the text by a page.
- The gear opens the feed sources: add, edit, delete, enable or disable.
- Adding a feed shows a list of known news and technology feeds, or lets you enter an address. The pills above the list show one category.

## Keys

| Where | Keys |
|---|---|
| Headlines | Up/Down move, Enter opens |
| Article | Up/Down scroll, Left/Right previous/next, Esc back |
| Feeds | Enter edits, Space enables or disables, Esc back |
| Add/edit | Enter goes to the next field, on the last field it saves |

## Limits

16 feeds, 20 articles per feed, about 3000 characters per article. Compressed (gzip) responses are not supported.

## Tests

`tests/run.sh` tests the parser and storage on the computer.
