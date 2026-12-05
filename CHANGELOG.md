# Changelog

All notable changes to this project are documented here. Format loosely follows
[Keep a Changelog](https://keepachangelog.com/); versioning is
[SemVer](https://semver.org/).

## [Unreleased]

### Added
- Support for the **M5Stack RFID 2** unit (WS1850S, MFRC522-family, I2C 0x28)
  with an in-tree driver (`mfrc522_i2c`). The reader is auto-detected at boot:
  RFID 2 first, then PN532. Scan, Classic dump/read/write and NTAG/Ultralight
  page read are wired up for either reader. On RFID 2 hardware, boot detection
  and Scan are confirmed; dump, block read/write and page read are still to
  be tested.
- Scan screen shows SAK and ATQA when the reader reports them (RFID 2). Tag
  typing then uses SAK instead of the UID-length guess.

### Changed
- Emulation is PN532-only. With an RFID 2 the menu item explains that and
  returns.
- Boot error now reads `No NFC reader found (check I2C wiring)`.

## [0.1.1] - 2026-12-05
Display fixes after first flash on real Cardputer ADV hardware.

### Changed
- Larger, monospaced UI font (`AsciiFont8x16`, about 2x the old height);
  every screen re-laid out on 16 px rows (6 content rows, 29 columns).
- NTAG/Ultralight page view shows two pages per row (pages 0–9 on screen,
  all 16 on serial). Long text such as the emulated URL wraps instead of
  running off-screen.
- Default display rotation is now `0`, which is upright on the ADV
  (`1`/`3` render sideways, `2` upside down).

### Added
- `r` on the main menu rotates the screen 90° per press; the choice is saved
  in NVS and restored at boot.

### Verified
- Flashed on a Cardputer ADV; boot, menu, font and orientation confirmed on
  the device. Tag read/write not yet verified on hardware.

## [0.1.0] - 2026-11-25
Initial version.

### Added
- PN532 wrapper (`nfc_tool`) over Adafruit PN532: bring-up, tag polling, and
  UID/type identification.
- MIFARE Classic support: authenticate with the six public default keys, full
  sector dump (1K/4K) to USB serial, single-block read, and guarded single-block
  write (block 0 and sector trailers refused, with a confirm screen).
- NTAG / Ultralight page read (pages 0–15).
- Type 4 NDEF **tag emulation** (`emulateNdefOnce`) with a header-only NDEF
  builder (`ndef.h`) for URI and text records; phone-tap read counter.
- Cardputer UI: off-screen sprite rendering, scrolling menu, and numeric / hex /
  text entry screens.
- PlatformIO project with two envs — `cardputer-adv` (default) and
  `cardputer-v11` — targeting the correct board, 8 MB flash, no PSRAM, and
  USB-CDC-on-boot for serial.
- Docs: README, full wiring guide (`WIRING.md`) with pinout and photo slots,
  usage walkthrough (`docs/USAGE.md`), developer guide (`docs/DEVELOPERS.md`),
  and MIT `LICENSE`.

### Known limitations
- Tag typing uses a UID-length heuristic (SAK not exposed by stock
  Adafruit_PN532), so a 7-byte Classic EV1 is misreported.
- Emulation presents an NDEF payload only; the PN532 cannot run MIFARE Crypto1
  or emulate an arbitrary UID, so it cannot impersonate a secured card.
- Compiles cleanly for both envs (espressif32 6.13.0, M5Cardputer 1.1.1,
  Adafruit PN532 1.3.4), but not yet tested on real hardware with a PN532.
