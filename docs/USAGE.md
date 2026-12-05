# Usage guide

A walkthrough of every screen in the Cardputer NFC Tool. For wiring see
[WIRING.md](../WIRING.md); for the code layout see [DEVELOPERS.md](DEVELOPERS.md).

## Boot

On power-up the firmware looks for a reader on the Grove I²C bus. It tries an
M5Stack RFID 2 / MFRC522 at 0x28 first, then a PN532. It shows one of:

- `RFID2/MFRC522 vXX` or `PN5xx vX.Y` in green — reader found. You drop into
  the main menu after ~1 s.
- `No NFC reader found (check I2C wiring)` in red, with `G2=SDA G1=SCL 5V GND`.
  The module didn't answer. Check the I²C mode switch and the Grove wiring
  ([WIRING.md §5](../WIRING.md#5-troubleshooting)), then reset.

## Controls

| Key | Action |
|:--|:--|
| `;` | move selection up |
| `.` | move selection down |
| `Enter` | select / confirm |
| `` ` `` | back / cancel / stop |
| digits | numeric entry (block numbers) |
| hex chars | data entry for writes |
| `y` | confirm a write (on the confirm screen only) |

Each screen prints its own key hints along the bottom.

## Main menu

```
> Scan / identify tag
  Dump MIFARE Classic
  Read Classic block
  Write Classic block
  Read NTAG/Ultralight
  Emulate NDEF tag
```

### 1. Scan / identify tag
Hold any 13.56 MHz ISO14443A tag to the PN532 antenna. Shows the **UID**
(4- or 7-byte), its length, and a best-guess **type** (MIFARE Classic vs
Ultralight/NTAG, inferred from UID length). Good first step to confirm the
reader and a tag are talking.

### 2. Dump MIFARE Classic
Walks every sector of a Classic 1K (16 sectors) or 4K (40 sectors). For each
sector it tries the six public default keys (key A then key B); on success it
reads every block in the sector. The screen shows live progress (current
sector, blocks read, sectors locked). The **full dump prints to USB serial**:

```
S00 B000 [A:FFFFFFFFFFFF] 04 AB CD EF 12 34 56 78 00 00 00 00 00 00 00 00
          │ │             └─ 16 data bytes
          │ └─ the key that worked (hex, no spaces)
          └─ A or B key slot
```

Sectors that don't use a default key are simply skipped and counted as
"locked" — this tool carries no key-recovery attack.

### 3. Read Classic block
Type a block number (0–63 for 1K, 0–255 for 4K), `Enter`. The tool auths that
block's sector with the default keys and prints the 16 bytes on two lines, plus
which key slot worked.

### 4. Write Classic block
1. Present your tag, type the destination block number.
2. Type **32 hex characters** (16 bytes). `Delete` backspaces; `Enter` when the
   counter reads `32/32`.
3. A **confirm screen** shows exactly what will be written where. Press `y` to
   commit, anything else to cancel.

**Guards:** block 0 (manufacturer block) and every sector trailer (the block
holding the keys/access bits) are refused by default, so a stray keypress can't
brick a tag. Remove that check in `actWriteBlock()` only if you know what you're
doing.

### 5. Read NTAG/Ultralight
Reads pages 0–15 of a 4-byte-page tag (NTAG21x, Ultralight) and lists them on
screen; also prints `P00 ..` lines to serial.

### 6. Emulate NDEF tag
Presents the Cardputer itself as a **Type 4 NDEF tag** a phone can tap to read.

1. Choose **URL** or **Plain text**.
2. Type the payload (for URL, the part after `https://`).
3. The tool arms as a tag and shows `Tap with a phone...` and a running **reads**
   count. Each successful phone read bumps the counter and logs
   `NDEF served (read #n)` to serial.
4. `` ` `` stops (it registers between reader sessions, not mid-tap).

**Needs a PN532.** With an RFID 2 / MFRC522 reader this menu item just shows
"not supported". That chip family can't act as a card.

**Scope:** this is real NDEF tag presentation — the same trick a phone uses to
share a link. It is *not* card cloning: the PN532 can't run MIFARE Crypto1 or
present an arbitrary UID in target mode, so it can't masquerade as a specific
secured card. See the README's "What emulation can and can't do".

## Capturing a dump on a PC

```powershell
pio device monitor -b 115200
```

Then run **Dump MIFARE Classic** / **Read NTAG** and copy the serial text. The
hex layout above is easy to post-process (e.g. compare two tags, or reassemble
into a `.mfd`-style image with a short script).
