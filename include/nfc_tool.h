// ============================================================================
//  nfc_tool.h  -  Reader wrapper for 13.56 MHz work.
//
//  Auto-detects one of two readers on the Grove I2C bus:
//    - PN532 (via Adafruit_PN532), address 0x24 - read/write + emulation
//    - MFRC522 family incl. the WS1850S in M5Stack's RFID 2 unit, address
//      0x28 (own driver, mfrc522_i2c.h) - read/write only
//
//  Scope is deliberately ordinary NFC development: enumerate a tag, read its
//  UID/SAK/ATQA, and read or write the data blocks of tags you own (MIFARE
//  Classic 1K/4K with standard keys, and NTAG/Ultralight pages). This is the
//  same surface libnfc / Adafruit expose; nothing here defeats a tag's own
//  security or emulates someone else's credential.
// ============================================================================
#pragma once

#include <Arduino.h>
#include <Adafruit_PN532.h>
#include "mfrc522_i2c.h"

namespace nfc {

// --- Wiring (M5Cardputer Grove port, HY2.0-4P) ------------------------------
//   Change these if you wire the reader elsewhere. The Cardputer's Grove port
//   exposes G1 and G2; G2=SDA, G1=SCL is the usual convention.
constexpr uint8_t PIN_SDA = 2;
constexpr uint8_t PIN_SCL = 1;
constexpr uint8_t PIN_IRQ = 0xFF;  // 0xFF = unused (polled mode)

// Tag technology we think we're looking at, inferred from SAK/UID length.
enum class TagKind : uint8_t {
    Unknown,
    MifareClassic1K,
    MifareClassic4K,
    MifareUltralight,   // includes NTAG21x
};

struct TagInfo {
    uint8_t  uid[10] = {0};
    uint8_t  uidLen  = 0;
    uint8_t  sak     = 0;
    uint16_t atqa    = 0;
    bool     haveSak = false;   // true when the reader reported SAK/ATQA
    TagKind  kind    = TagKind::Unknown;
};

// The six factory-default MIFARE Classic keys shipped on blank/transport tags.
// These are public (NXP app notes, every NFC library). A tag that was keyed by
// its owner will simply fail auth here — as it should.
extern const uint8_t DEFAULT_KEYS[][6];
constexpr uint8_t DEFAULT_KEY_COUNT = 6;

class NfcTool {
public:
    NfcTool();

    enum class Backend : uint8_t { None, Pn532, Rc522 };

    // Bring the reader up on I2C: tries the RFID 2 / MFRC522 at 0x28, then a
    // PN532. Returns false if neither answers (bad wiring, dead module).
    bool begin();

    Backend backend() const { return _backend; }
    // Only the PN532 can act as a card; the MFRC522 family cannot.
    bool canEmulate() const { return _backend == Backend::Pn532; }

    // Reader name + version, e.g. "PN532 v1.6" or "RFID2/MFRC522 v15".
    String versionString() const { return _version; }
    bool   ready() const { return _ready; }

    // Poll once for an ISO14443A tag. Fills `out` and returns true on success.
    // `timeoutMs` 0 = non-blocking single shot.
    bool poll(TagInfo& out, uint16_t timeoutMs = 100);

    // --- MIFARE Classic -----------------------------------------------------
    // Authenticate `block` using every default key in turn (keyA then keyB).
    // On success, `foundKey` (6 bytes) and `usedKeyB` tell you which worked.
    bool authWithDefaults(const TagInfo& tag, uint8_t block,
                          uint8_t foundKey[6], bool& usedKeyB);

    // Authenticate with a specific 6-byte key. useKeyB selects key slot B.
    bool auth(const TagInfo& tag, uint8_t block,
              const uint8_t key[6], bool useKeyB);

    // Read/write a 16-byte Classic block. Caller must auth its sector first.
    bool readBlock(uint8_t block, uint8_t data[16]);
    bool writeBlock(uint8_t block, const uint8_t data[16]);

    // --- Ultralight / NTAG --------------------------------------------------
    // Read a 4-byte page. writePage writes 4 bytes.
    bool readPage(uint8_t page, uint8_t data[4]);
    bool writePage(uint8_t page, const uint8_t data[4]);

    // --- Type 4 NDEF tag emulation ------------------------------------------
    // Arm the PN532 as an ISO14443-4 target that serves a single NDEF message
    // (`msg`/`msgLen`, as built by ndef::buildUri/buildText). Runs ONE reader
    // session: it blocks until a reader (phone) selects + reads the tag, or
    // until the PN532's internal timeout fires. Returns the EmuResult so the
    // UI can report what happened and re-arm.
    //
    // This is genuine tag *presentation* only. The PN532 cannot reproduce a
    // MIFARE Classic cipher or an arbitrary UID in target mode, so it does not
    // impersonate a secured access card; it offers the same thing "Android as
    // an NFC tag" does -- an NDEF payload a reader can pull.
    enum class EmuResult : uint8_t { Read, Timeout, Error };
    EmuResult emulateNdefOnce(const uint8_t* msg, uint16_t msgLen,
                              bool readOnly = true);

    const String& lastError() const { return _err; }

private:
    Adafruit_PN532 _pn532;
    Mfrc522I2C     _rc;
    Backend        _backend = Backend::None;
    String  _version;
    String  _err;
    bool    _ready = false;

    static TagKind classify(uint8_t sak, uint8_t uidLen, bool haveSak);
};

// Format `len` bytes of `buf` as "AB CD EF ..". Handy for the display.
String hexBytes(const uint8_t* buf, uint8_t len, char sep = ' ');

const char* tagKindName(TagKind k);

}  // namespace nfc
