// ============================================================================
//  nfc_tool.cpp  -  reader wrapper: PN532 or MFRC522-family backend.
// ============================================================================
#include "nfc_tool.h"
#include <Wire.h>

namespace nfc {

// Factory-default MIFARE Classic keys (public, from NXP AN1304 / libnfc).
const uint8_t DEFAULT_KEYS[][6] = {
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},  // blank / transport
    {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5},  // MAD key A
    {0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7},  // NDEF public
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // all-zero
    {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5},
    {0x4D, 0x3A, 0x99, 0xC3, 0x51, 0xDD},
};

NfcTool::NfcTool()
    : _pn532(PIN_IRQ, /*reset*/ 0xFF, &Wire), _rc(Wire) {}

bool NfcTool::begin() {
    Wire.begin(PIN_SDA, PIN_SCL);
    Wire.setClock(100000);
    _ready = false;
    _backend = Backend::None;

    // 1) MFRC522 family (M5Stack RFID 2 = WS1850S) at 0x28. A cheap probe
    //    with a clear yes/no, so try it first.
    if (_rc.begin(0x28)) {
        char buf[24];
        snprintf(buf, sizeof(buf), "RFID2/MFRC522 v%02X", _rc.version());
        _version = buf;
        _backend = Backend::Rc522;
        _ready = true;
        _err = "";
        return true;
    }

    // 2) PN532 at 0x24.
    _pn532.begin();
    uint32_t v = _pn532.getFirmwareVersion();
    if (!v) {
        _err = "No NFC reader found (check I2C wiring)";
        return false;
    }

    char buf[24];
    snprintf(buf, sizeof(buf), "PN5%lx v%lu.%lu",
             (v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF);
    _version = buf;

    // Retry-forever off, so poll() can time out and the UI stays responsive.
    _pn532.setPassiveActivationRetries(0x05);
    _pn532.SAMConfig();
    _backend = Backend::Pn532;
    _ready = true;
    _err = "";
    return true;
}

TagKind NfcTool::classify(uint8_t sak, uint8_t uidLen, bool haveSak) {
    if (haveSak) {
        // SAK per NXP AN10833.
        switch (sak & 0x7F) {
            case 0x08: case 0x09: case 0x28: case 0x88: return TagKind::MifareClassic1K;
            case 0x18: case 0x38: case 0x98:            return TagKind::MifareClassic4K;
            case 0x00:                                  return TagKind::MifareUltralight;
            default:                                    return TagKind::Unknown;
        }
    }
    // Stock Adafruit_PN532 doesn't surface SAK/ATQA, so fall back to the
    // UID-length heuristic: Classic 1K/4K ship a 4-byte UID, Ultralight/NTAG
    // a 7-byte UID. Not foolproof (7-byte Classic EV1 exists).
    if (uidLen == 7) return TagKind::MifareUltralight;
    if (uidLen == 4) return TagKind::MifareClassic1K;
    return TagKind::Unknown;
}

bool NfcTool::poll(TagInfo& out, uint16_t timeoutMs) {
    if (!_ready) { _err = "reader not ready"; return false; }

    uint8_t uid[10] = {0};
    uint8_t uidLen = 0;
    uint16_t atqa = 0;
    uint8_t sak = 0;
    bool haveSak = false;
    bool found = false;

    if (_backend == Backend::Rc522) {
        const uint32_t t0 = millis();
        do {
            found = _rc.select(uid, uidLen, atqa, sak);
            if (!found) delay(5);
        } while (!found && millis() - t0 < timeoutMs);
        haveSak = found;
    } else {
        found = _pn532.readPassiveTargetID(PN532_MIFARE_ISO14443A,
                                           uid, &uidLen, timeoutMs);
    }
    if (!found) return false;

    out = TagInfo{};
    memcpy(out.uid, uid, uidLen);
    out.uidLen  = uidLen;
    out.sak     = sak;
    out.atqa    = atqa;
    out.haveSak = haveSak;
    out.kind    = classify(sak, uidLen, haveSak);
    return true;
}

bool NfcTool::auth(const TagInfo& tag, uint8_t block,
                   const uint8_t key[6], bool useKeyB) {
    if (_backend == Backend::Rc522) {
        // Auth uses the last 4 UID bytes (all of a 4-byte UID).
        const uint8_t* uid4 = tag.uid + (tag.uidLen >= 4 ? tag.uidLen - 4 : 0);
        return _rc.auth(useKeyB, block, key, uid4);
    }
    return _pn532.mifareclassic_AuthenticateBlock(
        const_cast<uint8_t*>(tag.uid), tag.uidLen, block,
        useKeyB ? 1 : 0, const_cast<uint8_t*>(key));
}

bool NfcTool::authWithDefaults(const TagInfo& tag, uint8_t block,
                               uint8_t foundKey[6], bool& usedKeyB) {
    for (uint8_t slot = 0; slot < 2; ++slot) {     // 0 = key A, 1 = key B
        for (uint8_t i = 0; i < DEFAULT_KEY_COUNT; ++i) {
            if (auth(tag, block, DEFAULT_KEYS[i], slot == 1)) {
                memcpy(foundKey, DEFAULT_KEYS[i], 6);
                usedKeyB = (slot == 1);
                return true;
            }
            // A failed auth desyncs the crypto1 session; re-select the tag.
            TagInfo scratch;
            poll(scratch, 50);
        }
    }
    _err = "no default key worked for block " + String(block);
    return false;
}

bool NfcTool::readBlock(uint8_t block, uint8_t data[16]) {
    bool ok = (_backend == Backend::Rc522)
                  ? _rc.read16(block, data)
                  : _pn532.mifareclassic_ReadDataBlock(block, data);
    if (!ok) _err = "read failed @block " + String(block);
    return ok;
}

bool NfcTool::writeBlock(uint8_t block, const uint8_t data[16]) {
    bool ok = (_backend == Backend::Rc522)
                  ? _rc.write16(block, data)
                  : _pn532.mifareclassic_WriteDataBlock(block,
                                                        const_cast<uint8_t*>(data));
    if (!ok) _err = "write failed @block " + String(block);
    return ok;
}

bool NfcTool::readPage(uint8_t page, uint8_t data[4]) {
    uint8_t buf[16];  // Ultralight READ returns 4 pages; we keep the first.
    bool ok = (_backend == Backend::Rc522)
                  ? _rc.read16(page, buf)
                  : _pn532.mifareultralight_ReadPage(page, buf);
    if (!ok) { _err = "read failed @page " + String(page); return false; }
    memcpy(data, buf, 4);
    return true;
}

bool NfcTool::writePage(uint8_t page, const uint8_t data[4]) {
    bool ok = (_backend == Backend::Rc522)
                  ? _rc.write4(page, data)
                  : _pn532.mifareultralight_WritePage(page,
                                                      const_cast<uint8_t*>(data));
    if (!ok) _err = "write failed @page " + String(page);
    return ok;
}

// ---------------------------------------------------------------------------
//  Type 4 NDEF tag emulation.
//
//  We present two "files": a 15-byte Capability Container (CC, file E103) and
//  an NDEF file (E104) holding [NLEN hi][NLEN lo][ndef message]. A reader walks
//  SELECT application -> SELECT CC -> READ CC -> SELECT NDEF -> READ NDEF. We
//  answer each APDU with the data plus a status word (SW1 SW2).
// ---------------------------------------------------------------------------
namespace {

constexpr uint8_t SW_OK[2]       = {0x90, 0x00};
constexpr uint8_t SW_NOT_FOUND[2]= {0x6A, 0x82};
constexpr uint8_t SW_DENIED[2]   = {0x69, 0x85};
constexpr uint8_t SW_WRONG_P1[2] = {0x6B, 0x00};

enum Selected : uint8_t { SEL_NONE, SEL_APP, SEL_CC, SEL_NDEF };

// NDEF application AID (NFC Forum).
const uint8_t NDEF_AID[7] = {0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01};

}  // namespace

NfcTool::EmuResult NfcTool::emulateNdefOnce(const uint8_t* msg, uint16_t msgLen,
                                            bool readOnly) {
    if (!_ready) { _err = "reader not ready"; return EmuResult::Error; }
    if (!canEmulate()) { _err = "Emulation needs a PN532 reader"; return EmuResult::Error; }
    if (msgLen == 0 || msgLen > 0xFFFE) { _err = "bad NDEF length"; return EmuResult::Error; }

    // --- build the two files ------------------------------------------------
    const uint8_t cc[15] = {
        0x00, 0x0F,             // CCLEN
        0x20,                   // mapping version 2.0
        0x00, 0x3B,             // MLe  (max bytes we return in one READ)
        0x00, 0x34,             // MLc  (max bytes in one UPDATE)
        0x04,                   // T = NDEF File Control TLV
        0x06,                   // L = 6
        0xE1, 0x04,             // NDEF file id
        0x00, 0xFF,             // max NDEF file size (255)
        0x00,                   // read access: granted
        (uint8_t)(readOnly ? 0xFF : 0x00),  // write access
    };

    // NDEF file = 2-byte length prefix + message.
    uint8_t ndef[2 + 0xFE];
    ndef[0] = (uint8_t)(msgLen >> 8);
    ndef[1] = (uint8_t)(msgLen & 0xFF);
    memcpy(ndef + 2, msg, msgLen);
    const uint16_t ndefLen = 2 + msgLen;

    // --- go into target mode ------------------------------------------------
    if (_pn532.AsTarget() != 1) {
        // No initiator arrived within the PN532's window -> a plain timeout.
        return EmuResult::Timeout;
    }

    Selected sel = SEL_NONE;
    bool served = false;
    uint8_t apdu[64];

    for (;;) {
        uint8_t len = sizeof(apdu);
        if (_pn532.getDataTarget(apdu, &len) != 1 || len < 4) {
            // Reader released us (DESELECT) or a transport error -> session end.
            break;
        }

        uint8_t  resp[64];
        uint16_t rlen = 0;
        const uint8_t ins = apdu[1];

        auto putSW = [&](const uint8_t sw[2]) {
            resp[rlen++] = sw[0];
            resp[rlen++] = sw[1];
        };

        if (ins == 0xA4) {                               // SELECT
            if (apdu[2] == 0x04) {                       // by name (AID)
                sel = (apdu[4] >= 7 && !memcmp(apdu + 5, NDEF_AID, 7))
                          ? SEL_APP : SEL_NONE;
                putSW(sel == SEL_APP ? SW_OK : SW_NOT_FOUND);
            } else if (apdu[2] == 0x00 && len >= 7) {    // by file id
                uint16_t fid = (apdu[5] << 8) | apdu[6];
                if (fid == 0xE103)      { sel = SEL_CC;   putSW(SW_OK); }
                else if (fid == 0xE104) { sel = SEL_NDEF; putSW(SW_OK); }
                else                    { putSW(SW_NOT_FOUND); }
            } else {
                putSW(SW_WRONG_P1);
            }
        } else if (ins == 0xB0) {                        // READ BINARY
            const uint16_t off = (apdu[2] << 8) | apdu[3];
            uint8_t le = (len >= 5) ? apdu[4] : 0;
            if (le == 0 || le > 0x3B) le = 0x3B;

            const uint8_t* src = nullptr;
            uint16_t srcLen = 0;
            if (sel == SEL_CC)        { src = cc;   srcLen = sizeof(cc); }
            else if (sel == SEL_NDEF) { src = ndef; srcLen = ndefLen; served = true; }

            if (src && off <= srcLen) {
                uint16_t n = min<uint16_t>(le, srcLen - off);
                memcpy(resp, src + off, n);
                rlen = n;
                putSW(SW_OK);
            } else {
                putSW(SW_NOT_FOUND);
            }
        } else if (ins == 0xD6) {                        // UPDATE BINARY (write)
            putSW(readOnly ? SW_DENIED : SW_OK);         // we don't persist writes
        } else {
            putSW(SW_NOT_FOUND);
        }

        if (_pn532.setDataTarget(resp, rlen) != 1) break;
    }

    return served ? EmuResult::Read : EmuResult::Timeout;
}

// ---------------------------------------------------------------------------
String hexBytes(const uint8_t* buf, uint8_t len, char sep) {
    String s;
    char h[4];
    for (uint8_t i = 0; i < len; ++i) {
        snprintf(h, sizeof(h), "%02X", buf[i]);
        s += h;
        if (i + 1 < len && sep) s += sep;
    }
    return s;
}

const char* tagKindName(TagKind k) {
    switch (k) {
        case TagKind::MifareClassic1K:  return "MIFARE Classic 1K";
        case TagKind::MifareClassic4K:  return "MIFARE Classic 4K";
        case TagKind::MifareUltralight: return "Ultralight / NTAG";
        default:                        return "ISO14443A (unknown)";
    }
}

}  // namespace nfc
