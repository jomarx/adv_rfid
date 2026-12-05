# Developer guide

How the firmware is put together and how to extend it.

## Layout

```
platformio.ini        two build envs: cardputer-adv (default), cardputer-v11
include/nfc_tool.h     PN532 wrapper API + TagInfo/TagKind + default keys
include/ndef.h         header-only NDEF URI/text record builders
include/mfrc522_i2c.h  MFRC522-family (RFID 2 / WS1850S) I2C driver API
src/mfrc522_i2c.cpp    driver: WUPA + cascade select, Classic auth/read/write,
                       Ultralight page write, software CRC_A
src/nfc_tool.cpp       wrapper impl: begin, poll, Classic auth/read/write,
                       Ultralight pages, Type 4 NDEF emulation
src/main.cpp           UI: sprite rendering, menu, numeric/hex/text entry,
                       the six actions, setup()/loop()
```

Two layers, deliberately: `nfc_tool` knows only about the PN532 and tags and has
no UI dependency; `main.cpp` knows only about the Cardputer and calls into
`nfc_tool`. You can reuse `nfc_tool` on any ESP32 by dropping `main.cpp`.

## Dependencies

- **M5Cardputer ≥ 1.1.0** — display, keyboard, board init. 1.1.0 is the first
  release that supports the Cardputer ADV; older versions won't init the ADV.
  It pulls in M5Unified / M5GFX.
- **Adafruit PN532 + Adafruit BusIO** — the NFC transport. The read/write paths
  use the public `mifareclassic_*` / `mifareultralight_*` methods.

### The emulation dependency to watch

`NfcTool::emulateNdefOnce()` calls `AsTarget()`, `getDataTarget()` and
`setDataTarget()`. These exist in the mainline Adafruit PN532 library and the
M5Stack-bundled fork, but a few slim forks drop them. If emulation fails to
link, that's the cause — pin a library that includes target mode, or `#ifdef`
the feature out. Everything else (read/write/dump) uses only universally-present
methods.

## Reader backends

`NfcTool::begin()` probes the bus and picks a backend:

1. **Rc522**: an MFRC522-family chip at I2C 0x28, such as M5Stack's RFID 2
   (WS1850S). It has a clean ACK/VersionReg probe, so it's tried first. It uses
   the in-tree `Mfrc522I2C` driver, not a library.
2. **Pn532**: `Adafruit_PN532` at 0x24.

Every public `NfcTool` method branches on `_backend`, so `main.cpp` doesn't
care which reader is present. The one exception is `canEmulate()`: only the
PN532 can do target mode, and the UI checks it before opening the emulate
screen.

## How tags are classified

Stock `Adafruit_PN532::readPassiveTargetID()` returns only the UID, not SAK/ATQA,
so on the PN532 `classify()` uses the UID-length heuristic (the RFID 2
backend gets SAK during select and classifies from it exactly): 4-byte → Classic, 7-byte →
Ultralight/NTAG. This misreads 7-byte Classic EV1. If you need exact typing,
either upgrade to a library that surfaces SAK, or add a "force mode" toggle in
the UI and pass the chosen `TagKind` into the read actions.

## Common extensions

### Add your own MIFARE keys
Edit `DEFAULT_KEYS[]` in `src/nfc_tool.cpp` and bump `DEFAULT_KEY_COUNT` in
`nfc_tool.h`. `authWithDefaults()` tries them all (A then B). Keep the list
short — each failed auth forces a tag re-select, so many keys = slow dumps.

### Change the PN532 pins / bus
`PIN_SDA` / `PIN_SCL` / `PIN_IRQ` live at the top of `nfc_tool.h`. For SPI or
UART instead of I²C, swap the `Adafruit_PN532` constructor in the `NfcTool`
initializer list (`src/nfc_tool.cpp`) and adjust `begin()`.

### Add a menu action
1. Write an `actFoo()` in `src/main.cpp` using the helpers: `header()`,
   `waitForTag()`, `pauseMsg()`, `pickByte()`, `enterHex16()`, `enterText()`,
   and `flush()` to push the sprite.
2. Add its label to the `items[]` array in `loop()` and a `case` to the switch.
3. Bump the count passed to `runMenu(...)`.

### Rendering model
Everything draws into an off-screen `M5Canvas` sprite, then `flush()` blits it
to the display in one shot — no flicker. `header(title)` clears the sprite and
draws the title bar; actions draw below `y≈18` and call `flush()` when ready.

## The Type 4 emulation state machine

`emulateNdefOnce()` builds two in-memory "files":

- **CC (Capability Container, file `E103`)** — 15 bytes advertising a 2.0
  mapping, the NDEF file id `E104`, its max size, and read/write access
  (`readOnly` sets the write byte to `0xFF`).
- **NDEF file (`E104`)** — `[NLEN hi][NLEN lo]` followed by the NDEF message
  from `ndef::buildUri()` / `buildText()`.

After `AsTarget()` arms the chip, it loops on `getDataTarget()` and answers each
C-APDU:

| C-APDU | Handling |
|:--|:--|
| `00 A4 04 00 07 D2760000850101` | SELECT application → `90 00` if AID matches |
| `00 A4 00 0C 02 E103` / `E104` | SELECT file → remember which, `90 00` |
| `00 B0 <off> <le>` | READ BINARY → bytes from the selected file + `90 00` |
| `00 D6 ...` | UPDATE BINARY → `69 85` (denied) when read-only |
| other | `6A 82` |

A session ends when the reader deselects (next `getDataTarget()` fails); the UI
re-arms until you press `` ` ``. `served` tracks whether the NDEF file was
actually read, which distinguishes a real tap from an arm-timeout.

## Build gotchas (Windows)

- **`WinError 206: The filename or extension is too long`** during library
  install: the project sits in a deep folder and `.pio/libdeps/...` exceeds the
  260-char path limit. Point PlatformIO's workspace somewhere short:
  ```powershell
  $env:PLATFORMIO_WORKSPACE_DIR = "$HOME\.pio-cnfc"; pio run -e cardputer-adv
  ```
  (or enable Windows long paths, or clone to a short path like `C:\src\`).
- **`ModuleNotFoundError: No module named 'intelhex'`** when building
  `bootloader.bin`: PlatformIO was installed with plain `pip` into a Python that
  lacks esptool's deps. `pip install intelhex` in that same environment fixes it.

Verified build (PlatformIO 6.2, espressif32 6.13.0, M5Cardputer 1.1.1,
M5Unified 0.2.29, Adafruit PN532 1.3.4): both envs compile cleanly, ~560 KB
firmware, ~7% RAM / ~17% flash.

## Building without PlatformIO (Arduino IDE)
Install the same libraries via Library Manager, select an ESP32-S3 board
(Dev Module, 8 MB flash, USB CDC On Boot = Enabled, PSRAM = Disabled), and drop
the `src/` + `include/` files into a sketch. The PlatformIO envs just encode
those same settings.
