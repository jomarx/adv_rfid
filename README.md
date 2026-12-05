# Cardputer NFC Tool

A small, menu-driven **13.56 MHz NFC utility** for the **M5Stack Cardputer**
(ESP32-S3). It drives either a **PN532** reader or an **M5Stack RFID 2** unit
(MFRC522-family) over the Grove I2C port, and detects which one is plugged in.

It's a pocket version of the `nfc-list` / `nfc-mfclassic` workflow for tags you
own: identify a tag, dump MIFARE Classic sectors with the public default keys,
read/write individual blocks, and read NTAG/Ultralight pages. Full dumps are
mirrored to the USB serial console so you can capture them on a PC.

> Intended for working with your own tags and blanks — development, NDEF
> authoring, access-control prototyping, and learning how ISO14443A tags are
> laid out. Tags that have been keyed by their owner will simply fail
> authentication; this firmware carries no key-recovery attack.

## Documentation

| Doc | What's in it |
|:--|:--|
| [WIRING.md](WIRING.md) | Full PN532↔Cardputer pinout, mode switches, diagram, photos, troubleshooting |
| [docs/USAGE.md](docs/USAGE.md) | Screen-by-screen walkthrough of all six actions + serial capture |
| [docs/DEVELOPERS.md](docs/DEVELOPERS.md) | Architecture, dependencies, and how to extend (keys, pins, menu actions) |
| [CHANGELOG.md](CHANGELOG.md) | Version history |

## Features

| Menu item | What it does |
|---|---|
| **Scan / identify** | Reads UID (4- or 7-byte) and guesses the tag family |
| **Dump MIFARE Classic** | Walks all sectors (1K = 16, 4K = 40), auths each with the 6 default keys (A then B), reads every readable block, prints the full dump to serial |
| **Read Classic block** | Auth + read a single block you choose |
| **Write Classic block** | Auth + write 16 bytes you type in hex, with a confirm screen. Block 0 and sector trailers are blocked by default |
| **Read NTAG/Ultralight** | Reads pages 0–15 of a 4-byte-page tag |
| **Emulate NDEF tag** *(PN532 only)* | Presents a Type 4 tag carrying a URL or text NDEF record you type in, so a phone tap reads it. Counts reads; `` ` `` stops |

### What emulation can and can't do

The PN532's target mode lets it act as an **ISO14443-4 (Type 4) NDEF tag** — the
same thing your phone does when it shares a link over NFC. A reader taps it and
pulls the NDEF message (URL, text, etc.). That's the emulation this firmware
does, and it's genuinely useful for testing readers and NDEF payloads.

It **cannot** impersonate a secured card: the PN532 can't run the MIFARE Classic
Crypto1 cipher in target mode, and it can't present an arbitrary UID that a
reader will accept as a specific physical card. Cloning/emulating an access
credential is out of scope here — that's what a Chameleon Ultra or Proxmark3
exists for. This keeps the tool firmly in the "work with your own tags / test
your own readers" lane.

## Hardware & wiring

- **M5Stack Cardputer** — both boards are supported:
  - **Cardputer ADV** (Stamp-S3A, ESP32-S3FN8, 8 MB flash, no PSRAM) — the current model; build env `cardputer-adv` (default).
  - **Cardputer v1.1** (Stamp-S3, also ESP32-S3FN8) — the discontinued original; build env `cardputer-v11`.
- **A reader**, either one:
  - **PN532 module** in **I2C mode** (set both DIP/solder-jumper switches to I2C). This supports everything, including emulation.
  - **M5Stack RFID 2 unit** (WS1850S, MFRC522-compatible, I2C 0x28). It plugs straight into the Grove port. It supports scanning, dumping and read/write, but **not emulation**, because the chip can't act as a card. Scan also shows the tag's SAK/ATQA, so tag typing is exact.

Connect the PN532 to the Cardputer's Grove (HY2.0-4P) port:

| PN532 | Cardputer Grove | GPIO | Notes |
|---|---|---|---|
| VCC | 🔴 **5V** | — | Grove supplies 5 V; common blue/red PN532 boards regulate to 3.3 V on-board and keep I²C at a 3.3 V-safe level |
| GND | ⚫ **GND** | — | |
| SDA | 🟡 **G2** | GPIO2 | `PIN_SDA = 2` in `nfc_tool.h` |
| SCL | ⚪ **G1** | GPIO1 | `PIN_SCL = 1` in `nfc_tool.h` |

The ADV Grove port is a `PORT.CUSTOM` port whose G1/G2 default to UART; the
firmware re-tasks them as an I²C bus. ESP32-S3 GPIOs are **not 5 V-tolerant**,
so only wire SDA/SCL to a board whose I²C lines sit at 3.3 V (all the common
breakouts do). If your port breaks out different pins, change `PIN_SDA` /
`PIN_SCL` at the top of `include/nfc_tool.h`.

**→ Full pinout, mode-switch settings, diagram, photos and troubleshooting:
[WIRING.md](WIRING.md).**

## Build & flash

Uses [PlatformIO](https://platformio.org/). Pick the env for your board
(`cardputer-adv` is the default):

```powershell
pio run -e cardputer-adv                 # build for Cardputer ADV
pio run -e cardputer-adv -t upload       # flash over USB-C
pio device monitor -b 115200             # serial for full dumps
```

For the original v1.1 board use `-e cardputer-v11` instead.

The ADV env targets `esp32-s3-devkitc-1` (M5Stack's own documented config for
the ADV) with no-PSRAM memory type and USB-CDC-on-boot enabled so the serial
dump works over USB-C. It pulls in `M5Cardputer` (≥ 1.1.0, the first version
with ADV support), `M5Unified`, `Adafruit PN532`, and `Adafruit BusIO`.

## Controls

- `;` / `.`  — move menu selection up / down
- `Enter` — select
- `` ` `` — back / cancel
- `r` (main menu) — rotate the screen 90° per press; the choice is saved across reboots
- Per-action prompts cover the rest (digit entry, `y` to confirm a write).

## Project layout

```
adv_rfid/
├─ platformio.ini        board + library deps (ADV + v1.1 envs)
├─ WIRING.md             full PN532 wiring guide + photos
├─ include/nfc_tool.h    PN532 wrapper API
├─ include/ndef.h        NDEF URI/text message builders (for emulation)
├─ include/mfrc522_i2c.h MFRC522 / RFID 2 I2C driver API
├─ src/nfc_tool.cpp      reader wrapper: picks PN532 or RFID 2, keys, auth, read, write, Type 4 emu
├─ src/mfrc522_i2c.cpp   MFRC522 / RFID 2 driver (select, Classic auth/read/write, Ultralight)
├─ src/main.cpp          Cardputer UI, menu, and the six actions
└─ images/               photos referenced by WIRING.md
```

## Notes & limitations

- **Tag typing** on the RFID 2 uses the tag's SAK, so it's exact. On the PN532 it uses the UID-length heuristic (4-byte → Classic, 7-byte →
  Ultralight/NTAG) because stock `Adafruit_PN532` doesn't surface SAK/ATQA.
  A 7-byte Classic EV1 will be misread; add a "force mode" toggle if you need it.
- **Default keys only.** `DEFAULT_KEYS[]` in `nfc_tool.cpp` holds the six public
  factory keys. Add your own keys to that array for tags you've personalised.
- After a failed Classic auth the crypto1 session desyncs, so the tool
  re-selects the tag between key attempts — dumps are therefore not instant.
- Writes are guarded: block 0 and sector trailers are refused, and every write
  shows a confirm screen first so you can't clobber a tag by a stray keypress.

## License

MIT — see [LICENSE](LICENSE). Do what you like, no warranty.
