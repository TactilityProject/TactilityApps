# NFC Tool

Reads and writes NFC tags on devices with an NFC reader, such as the LilyGO T-Embed CC1101 (Plus) and the T-Lora Pager.

- The **Read** tab looks for a tag all the time. Hold a tag against the reader to see its type, UID and capacity, and the content: text, links and Wi-Fi networks. The passwords of Wi-Fi networks are shown too.
- For MIFARE Classic tags, the Read tab shows the raw data of the sectors that open with a well-known key, and that key.
- The **Write** tab replaces the content of a tag. Choose what to write, then hold a tag against the reader. The content is read back to check it.
- **Erase tag** replaces the content with an empty record.

The reader is only on while the app is looking for a tag.

## Terminal command

The `nfc` command does the same from the Terminal or `tt shell`:

| Command | |
|---------|---|
| `nfc info` | Shows the reader and what it supports |
| `nfc scan` | Shows the type, UID and capacity of a tag |
| `nfc read` | Shows the text, links and Wi-Fi networks on a tag |
| `nfc write text "Hello there"` | Replaces the content of a tag. The content is read back to check it. |
| `nfc write uri tactilityproject.org` | |
| `nfc write wifi "My network" password` | Leave out the password for an open network |
| `nfc erase` | Replaces the content with an empty record |
| `nfc dump` | Shows the raw data: pages, blocks, or the sectors of a MIFARE Classic tag |

When a tag is lost while it is written, hold the same tag against the reader again. The command stops when it finds another tag.

Commands wait for a tag until Ctrl+C. `nfc -t 10 read` waits for up to 10 seconds. The exit code is 0 on success, 1 on failure, 2 for wrong arguments and 130 after Ctrl+C.

## Supported tags

| Tags                                          | Identify | Read and write content |
|-----------------------------------------------|----------|------------------------|
| NFC Forum Type 2 (NTAG21x, MIFARE Ultralight) | Yes      | Yes                    |
| NFC Forum Type 5 (ISO 15693, e.g. ICODE)      | Yes      | Yes                    |
| MIFARE Classic                                | Yes      | No, only the raw data of sectors |
| FeliCa, ISO 14443-4 (such as bank cards and passports) | Yes | No |

The reader of the T-Embed (PN532) can't detect ISO 15693 tags.
