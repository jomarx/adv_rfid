// ============================================================================
//  Cardputer NFC Tool  -  main.cpp
//
//  A small menu-driven 13.56 MHz NFC utility for the M5Stack Cardputer with a
//  PN532 or M5Stack RFID 2 (MFRC522-family) reader on the Grove I2C port.
//  Think of it as a pocket "nfc-list / nfc-mfclassic" for tags you own: read
//  UID + type, dump MIFARE Classic sectors with default keys, write a single
//  block, and read NTAG/Ultralight pages.
//
//  Controls (Cardputer keyboard):
//     ; .            move menu selection up / down
//     Enter          select
//     `              back to main menu
//     r              (main menu) rotate the screen 90 degrees, remembered
//  On-screen prompts cover the per-action keys (e.g. confirm a write).
// ============================================================================
#include <M5Cardputer.h>
#include <Preferences.h>
#include "nfc_tool.h"
#include "ndef.h"

using nfc::NfcTool;
using nfc::TagInfo;
using nfc::hexBytes;
using nfc::tagKindName;

// ---- display settings ------------------------------------------------------
// Display rotation 0-3 (90 degrees per step). The `r` key on the main menu
// steps through all four and saves the choice, so this is only the first-boot
// default. On the ADV, 0 is upright (1/3 sideways, 2 upside down).
static constexpr uint8_t DEFAULT_ROTATION = 0;

// Monospaced 8x16 font: 30 columns x 6 content rows on the 240x135 screen.
// Monospace keeps hex dumps aligned. To go bigger, raise TEXT_SCALE (2 = 16x32,
// but then only ~3 rows fit and the screens below will need trimming).
static const lgfx::IFont* const UI_FONT = &fonts::AsciiFont8x16;
static constexpr float TEXT_SCALE = 1.0f;

// ---- layout ----------------------------------------------------------------
//   y=0   ┌ title bar (HEADER_H)
//   y=19  │ row 0 .. row 5  (LINE_H each)
//   y=119 └ footer hint line
static constexpr int HEADER_H = 18;
static constexpr int LINE_H   = 16;
static constexpr int MARGIN_X = 4;
static constexpr int COLS     = 29;   // usable chars per line after the margin

static M5Canvas canvas(&M5Cardputer.Display);
static NfcTool  reader;
static Preferences prefs;
static uint8_t  rotation = DEFAULT_ROTATION;

static constexpr uint16_t COL_BG    = 0x0000;
static constexpr uint16_t COL_FG    = 0xFFFF;
static constexpr uint16_t COL_HILITE= 0xFD20;  // amber
static constexpr uint16_t COL_DIM   = 0x7BEF;
static constexpr uint16_t COL_OK    = 0x07E0;
static constexpr uint16_t COL_ERR   = 0xF800;

static int rowY(int n)  { return HEADER_H + 1 + n * LINE_H; }
static int footerY()    { return canvas.height() - LINE_H; }

// Print `s` on content row `n` in `color`, clipped to one line.
static void line(int n, uint16_t color, const String& s) {
    canvas.setTextColor(color, COL_BG);
    canvas.setCursor(MARGIN_X, rowY(n));
    canvas.print(s.length() > COLS ? s.substring(0, COLS) : s);
}

// Print `s` starting at row `n`, wrapping onto up to `maxRows` rows.
// Returns the number of rows used.
static int lineWrap(int n, uint16_t color, const String& s, int maxRows = 2) {
    int used = 0;
    for (unsigned off = 0; off < s.length() && used < maxRows; off += COLS)
        line(n + used++, color, s.substring(off, off + COLS));
    return used ? used : 1;
}

static void footer(const String& hint, uint16_t color = COL_DIM) {
    canvas.setTextColor(color, COL_BG);
    canvas.setCursor(MARGIN_X, footerY());
    canvas.print(hint.length() > COLS ? hint.substring(0, COLS) : hint);
}

static void header(const char* title) {
    canvas.fillSprite(COL_BG);
    canvas.fillRect(0, 0, canvas.width(), HEADER_H, COL_HILITE);
    canvas.setTextColor(COL_BG, COL_HILITE);
    canvas.setCursor(MARGIN_X, 1);
    canvas.print(title);
}

static void flush() { canvas.pushSprite(0, 0); }

// Set the panel rotation and (re)build the sprite to match the new
// width/height, since a 90-degree step swaps them.
static void applyRotation() {
    M5Cardputer.Display.setRotation(rotation);
    M5Cardputer.Display.fillScreen(COL_BG);
    canvas.deleteSprite();
    canvas.setColorDepth(16);
    canvas.createSprite(M5Cardputer.Display.width(),
                        M5Cardputer.Display.height());
    canvas.setFont(UI_FONT);
    canvas.setTextSize(TEXT_SCALE);
    canvas.setTextWrap(false);
}

static void flipRotation() {
    rotation = (rotation + 1) % 4;
    applyRotation();
    prefs.putUChar("rotv3", rotation);
}

// Wait until a key is pressed, return the first character (0 if only modifier).
static char waitKey() {
    for (;;) {
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto st = M5Cardputer.Keyboard.keysState();
            if (st.enter) return '\n';
            if (st.del)   return 0x08;
            if (!st.word.empty()) return st.word[0];
        }
        delay(5);
    }
}

// ---- generic list menu -----------------------------------------------------
// Shows up to 6 items. With `allowFlip`, the `r` key flips the screen.
static int runMenu(const char* title, const char* const* items, int n,
                   bool allowFlip = false) {
    int sel = 0;
    for (;;) {
        header(title);
        for (int i = 0; i < n && i < 6; ++i)
            line(i, i == sel ? COL_HILITE : COL_FG,
                 String(i == sel ? "> " : "  ") + items[i]);
        footer(allowFlip ? ";/. move Enter ok r rot" : ";/. move Enter ok ` back");
        flush();

        char k = waitKey();
        if (k == '\n') return sel;
        if (k == '`')  return -1;
        if (k == ';')  sel = (sel - 1 + n) % n;   // up
        if (k == '.')  sel = (sel + 1) % n;       // down
        if (allowFlip && (k == 'r' || k == 'R')) flipRotation();
    }
}

// ---- wait for a tag, with a cancel path ------------------------------------
static bool waitForTag(TagInfo& tag, const char* prompt) {
    header("Present tag");
    lineWrap(0, COL_FG, prompt);
    footer("` cancel");
    flush();

    for (;;) {
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto st = M5Cardputer.Keyboard.keysState();
            if (!st.word.empty() && st.word[0] == '`') return false;
        }
        if (reader.poll(tag, 120)) return true;
        delay(10);
    }
}

// ---- show a status on row 5, wait for any key ------------------------------
static void pauseMsg(const String& msg, uint16_t color = COL_FG) {
    canvas.fillRect(0, rowY(5), canvas.width(), LINE_H, COL_BG);
    line(5, color, msg);
    canvas.fillRect(0, footerY(), canvas.width(), LINE_H, COL_BG);
    footer("press any key");
    flush();
    waitKey();
}

// ============================================================================
//  Actions  (content rows 0-4; row 5 is the status line)
// ============================================================================

// 1. Read & identify ---------------------------------------------------------
static void actScan() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold a 13.56 MHz tag to the reader")) return;

    header("Tag identity");
    line(0, COL_OK, "UID (" + String(tag.uidLen) + " bytes)");
    line(1, COL_FG, hexBytes(tag.uid, tag.uidLen));
    if (tag.haveSak) {
        char sa[24];
        snprintf(sa, sizeof(sa), "SAK %02X  ATQA %04X", tag.sak, tag.atqa);
        line(2, COL_DIM, sa);
    }
    line(3, COL_DIM, "Type:");
    line(4, COL_FG, tagKindName(tag.kind));
    pauseMsg("read ok", COL_OK);
}

// 2. Dump MIFARE Classic with default keys -----------------------------------
static void actDumpClassic() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold a MIFARE Classic tag")) return;
    if (tag.kind == nfc::TagKind::MifareUltralight) {
        header("Dump Classic");
        lineWrap(0, COL_FG, "This looks like an Ultralight / NTAG tag.");
        pauseMsg("not a Classic tag", COL_ERR);
        return;
    }

    const uint16_t blocks  = (tag.kind == nfc::TagKind::MifareClassic4K) ? 256 : 64;
    const uint8_t  sectors = (tag.kind == nfc::TagKind::MifareClassic4K) ? 40 : 16;
    uint16_t okCount = 0;
    uint8_t  failCount = 0;

    for (uint8_t s = 0; s < sectors; ++s) {
        // Sector->first block: sectors 0..31 are 4 blocks, 32..39 are 16.
        uint16_t first = (s < 32) ? s * 4 : 128 + (s - 32) * 16;
        uint8_t foundKey[6]; bool keyB;

        if (reader.authWithDefaults(tag, first, foundKey, keyB)) {
            uint8_t cnt = (s < 32) ? 4 : 16;
            for (uint8_t b = 0; b < cnt && first + b < blocks; ++b) {
                uint8_t data[16];
                if (reader.readBlock(first + b, data)) {
                    ++okCount;
                    Serial.printf("S%02u B%03u [%c:%s] %s\n", s, first + b,
                                  keyB ? 'B' : 'A',
                                  hexBytes(foundKey, 6, 0).c_str(),
                                  hexBytes(data, 16).c_str());
                }
            }
        } else {
            ++failCount;
        }

        // live progress
        header("Dump Classic");
        line(0, COL_FG,  "Sector " + String(s + 1) + "/" + String(sectors));
        line(1, COL_OK,  "Blocks read: " + String(okCount));
        line(2, COL_DIM, "Locked: " + String(failCount));
        flush();
    }

    line(3, COL_FG, "Full dump on USB serial");
    pauseMsg(okCount ? "dump complete" : "no sectors readable",
             okCount ? COL_OK : COL_ERR);
}

// 3. Read one Classic block (auth with defaults) -----------------------------
static uint8_t pickByte(const char* title, const char* label) {
    // Numeric entry: type digits, Enter to accept. 0xFF = cancelled.
    String buf;
    for (;;) {
        header(title);
        line(0, COL_FG, String(label) + ": " + buf + "_");
        footer("digits  Enter ok  ` back");
        flush();
        char k = waitKey();
        if (k == '\n' && buf.length()) break;
        if (k == '`')  return 0xFF;
        if (k == 0x08 && buf.length()) buf.remove(buf.length() - 1);
        if (k >= '0' && k <= '9' && buf.length() < 3) buf += k;
    }
    int v = buf.toInt();
    return (uint8_t)(v > 254 ? 254 : v);
}

static void actReadBlock() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold a MIFARE Classic tag")) return;

    uint8_t block = pickByte("Read block", "Block #");
    if (block == 0xFF) return;

    uint8_t key[6]; bool keyB;
    if (!reader.authWithDefaults(tag, block, key, keyB)) {
        header("Read block");
        lineWrap(0, COL_FG, reader.lastError());
        pauseMsg("auth failed", COL_ERR);
        return;
    }
    uint8_t data[16];
    bool ok = reader.readBlock(block, data);

    header("Read block");
    line(0, COL_DIM, "Block " + String(block) + "  key " + (keyB ? "B" : "A"));
    if (ok) {
        line(1, COL_FG, hexBytes(data, 8));
        line(2, COL_FG, hexBytes(data + 8, 8));
        pauseMsg("read ok", COL_OK);
    } else {
        lineWrap(1, COL_FG, reader.lastError());
        pauseMsg("read failed", COL_ERR);
    }
}

// 4. Write one Classic block (own tag, explicit confirm) ---------------------
static bool enterHex16(uint8_t out[16]) {
    // Enter 32 hex chars. Del backspaces; Enter when 32 reached.
    String buf;
    for (;;) {
        header("Write: 16 bytes hex");
        line(0, COL_FG, buf.substring(0, 16));
        line(1, COL_FG, buf.substring(16));
        footer(String(buf.length()) + "/32 Enter ok ` back");
        flush();
        char k = waitKey();
        if (k == '`') return false;
        if (k == '\n' && buf.length() == 32) break;
        bool hex = (k >= '0' && k <= '9') || (k >= 'a' && k <= 'f') ||
                   (k >= 'A' && k <= 'F');
        if (hex && buf.length() < 32) buf += (char)toupper(k);
        if (k == 0x08 && buf.length()) buf.remove(buf.length() - 1);
    }
    for (int i = 0; i < 16; ++i)
        out[i] = strtol(buf.substring(i * 2, i * 2 + 2).c_str(), nullptr, 16);
    return true;
}

static void actWriteBlock() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold YOUR tag to write")) return;

    uint8_t block = pickByte("Write block", "Block #");
    if (block == 0xFF) return;

    // Refuse block 0 (manufacturer) and sector trailers by default.
    bool trailer = ((block < 128) ? (block % 4 == 3) : (block % 16 == 15));
    if (block == 0 || trailer) {
        header("Write block");
        lineWrap(0, COL_FG, "Block 0 and sector trailers are protected.");
        pauseMsg("write blocked", COL_ERR);
        return;
    }

    uint8_t data[16];
    if (!enterHex16(data)) return;

    // Confirm screen — shows exactly what will be written where.
    header("Confirm write");
    line(0, COL_FG, "To block " + String(block) + ":");
    line(1, COL_FG, hexBytes(data, 8));
    line(2, COL_FG, hexBytes(data + 8, 8));
    footer("y = WRITE  other = cancel", COL_ERR);
    flush();
    if (waitKey() != 'y') return;

    uint8_t key[6]; bool keyB;
    if (!reader.authWithDefaults(tag, block, key, keyB)) {
        header("Write block");
        lineWrap(0, COL_FG, reader.lastError());
        pauseMsg("auth failed", COL_ERR);
        return;
    }
    bool ok = reader.writeBlock(block, data);
    header("Write block");
    if (!ok) lineWrap(0, COL_FG, reader.lastError());
    pauseMsg(ok ? "write ok" : "write failed", ok ? COL_OK : COL_ERR);
}

// 5. Read NTAG / Ultralight pages --------------------------------------------
//    Reads pages 0-15 (all go to serial); shows 0-9, two per row.
static void actReadPages() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold an NTAG / Ultralight tag")) return;

    header("Pages 0-9");
    uint8_t got = 0;
    for (uint8_t p = 0; p < 16; ++p) {
        uint8_t data[4];
        if (!reader.readPage(p, data)) break;
        ++got;
        Serial.printf("P%02u %s\n", p, hexBytes(data, 4).c_str());
        if (p < 10) {
            char cell[16];
            snprintf(cell, sizeof(cell), "%02u %s", p, hexBytes(data, 4, 0).c_str());
            canvas.setTextColor(COL_FG, COL_BG);
            canvas.setCursor(MARGIN_X + (p % 2) * 120, rowY(p / 2));
            canvas.print(cell);
        }
    }
    pauseMsg(got ? String(got) + " pages, all on serial" : "read failed",
             got ? COL_OK : COL_ERR);
}

// 6. Emulate an NDEF tag ------------------------------------------------------
//    Build a URI or text NDEF message and present it as a Type 4 tag until the
//    user backs out. Good for tapping with a phone to confirm the payload.
static bool enterText(const char* title, const char* label, String& out,
                      uint16_t maxLen) {
    String buf = out;
    for (;;) {
        header(title);
        line(0, COL_DIM, String(label));
        // Show the tail of the text across rows 1-4 so the cursor stays visible.
        String shown = buf + "_";
        const unsigned cap = COLS * 4;
        if (shown.length() > cap) shown = shown.substring(shown.length() - cap);
        lineWrap(1, COL_FG, shown, 4);
        footer(String(buf.length()) + "/" + String(maxLen) + " Enter ok ` back");
        flush();

        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto st = M5Cardputer.Keyboard.keysState();
            if (st.enter) { out = buf; return true; }
            if (st.del && buf.length()) buf.remove(buf.length() - 1);
            for (char c : st.word) {
                if (c == '`') return false;
                if (buf.length() < maxLen && c >= 0x20 && c < 0x7F) buf += c;
            }
        }
        delay(5);
    }
}

static void actEmulate() {
    if (!reader.canEmulate()) {
        header("Emulate NDEF tag");
        lineWrap(0, COL_FG, "The RFID 2 / MFRC522 reader can't act as a card.", 2);
        lineWrap(2, COL_DIM, "Emulation needs a PN532 module.", 2);
        pauseMsg("not supported", COL_ERR);
        return;
    }
    static const char* kinds[] = {"URL (https://)", "Plain text"};
    int kind = runMenu("Emulate: payload", kinds, 2);
    if (kind < 0) return;

    uint8_t msg[200];
    uint16_t msgLen = 0;
    String val;

    if (kind == 0) {
        val = "example.com";
        if (!enterText("Emulate URL", "https://", val, 180)) return;
        msgLen = ndef::buildUri(msg, sizeof(msg), ndef::UriPrefix::Https, val);
    } else {
        val = "hello from Cardputer";
        if (!enterText("Emulate text", "Text:", val, 180)) return;
        msgLen = ndef::buildText(msg, sizeof(msg), val);
    }
    if (msgLen == 0) {
        header("Emulate");
        pauseMsg("payload too long", COL_ERR);
        return;
    }

    // Emulation loop: re-arm after each reader session; ` to stop.
    uint16_t reads = 0;
    for (;;) {
        header("Emulating NDEF tag");
        int used = lineWrap(0, COL_OK, kind == 0 ? "https://" + val : val);
        line(used + 1, COL_FG, "Tap with a phone...");
        line(used + 2, COL_FG, "Reads: " + String(reads));
        footer("` stop");
        flush();

        // Let the user bail before we block in AsTarget().
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto st = M5Cardputer.Keyboard.keysState();
            if (!st.word.empty() && st.word[0] == '`') return;
        }

        auto r = reader.emulateNdefOnce(msg, msgLen, /*readOnly=*/true);
        if (r == NfcTool::EmuResult::Read) {
            ++reads;
            Serial.printf("NDEF served (read #%u)\n", reads);
        } else if (r == NfcTool::EmuResult::Error) {
            header("Emulating NDEF tag");
            lineWrap(0, COL_FG, reader.lastError());
            pauseMsg("emulation error", COL_ERR);
            return;
        }
        // Timeout just loops and re-arms.
    }
}

// ============================================================================
//  Boot + loop
// ============================================================================
void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    Serial.begin(115200);

    prefs.begin("cnfc", false);
    // New NVS key so a board that saved an earlier wrong rotation
    // picks up the new default.
    rotation = prefs.getUChar("rotv3", DEFAULT_ROTATION);
    if (rotation > 3) rotation = DEFAULT_ROTATION;
    applyRotation();

    header("Cardputer NFC");
    line(0, COL_FG, "Looking for reader...");
    flush();

    if (!reader.begin()) {
        lineWrap(1, COL_ERR, reader.lastError());
        line(3, COL_DIM, "G2=SDA G1=SCL 5V GND");
        line(4, COL_DIM, "See WIRING.md");
        flush();
        delay(4000);
    } else {
        line(1, COL_OK, reader.versionString());
        flush();
        delay(1200);
    }
}

void loop() {
    static const char* items[] = {
        "Scan / identify tag",
        "Dump MIFARE Classic",
        "Read Classic block",
        "Write Classic block",
        "Read NTAG/Ultralight",
        "Emulate NDEF tag",
    };
    int choice = runMenu("Cardputer NFC", items, 6, /*allowFlip=*/true);
    switch (choice) {
        case 0: actScan();        break;
        case 1: actDumpClassic(); break;
        case 2: actReadBlock();   break;
        case 3: actWriteBlock();  break;
        case 4: actReadPages();   break;
        case 5: actEmulate();     break;
        default: break;  // ` at top menu just redraws
    }
}
