// ============================================================================
//  Cardputer NFC Tool  -  main.cpp
//
//  A small menu-driven 13.56 MHz NFC utility for the M5Stack Cardputer with a
//  PN532 reader on the Grove I2C port. Think of it as a pocket "nfc-list /
//  nfc-mfclassic" for tags you own: read UID + type, dump MIFARE Classic
//  sectors with default keys, write a single block, and read NTAG/Ultralight
//  pages.
//
//  Controls (Cardputer keyboard):
//     arrows / ; .   move menu selection
//     Enter          select
//     `              back to main menu
//  On-screen prompts cover the per-action keys (e.g. confirm a write).
// ============================================================================
#include <M5Cardputer.h>
#include "nfc_tool.h"
#include "ndef.h"

using nfc::NfcTool;
using nfc::TagInfo;
using nfc::hexBytes;
using nfc::tagKindName;

// ---- display helpers -------------------------------------------------------
static M5Canvas canvas(&M5Cardputer.Display);
static NfcTool  reader;

static constexpr uint16_t COL_BG    = 0x0000;
static constexpr uint16_t COL_FG    = 0xFFFF;
static constexpr uint16_t COL_HILITE= 0xFD20;  // amber
static constexpr uint16_t COL_DIM   = 0x7BEF;
static constexpr uint16_t COL_OK    = 0x07E0;
static constexpr uint16_t COL_ERR   = 0xF800;

static void header(const char* title) {
    canvas.fillSprite(COL_BG);
    canvas.setTextColor(COL_BG, COL_HILITE);
    canvas.fillRect(0, 0, canvas.width(), 14, COL_HILITE);
    canvas.setCursor(3, 3);
    canvas.print(title);
    canvas.setTextColor(COL_FG, COL_BG);
    canvas.setCursor(0, 18);
}

static void flush() { canvas.pushSprite(0, 0); }

// Wait until a key is pressed, return the first character (0 if only modifier).
static char waitKey() {
    for (;;) {
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto st = M5Cardputer.Keyboard.keysState();
            if (st.enter) return '\n';
            if (!st.word.empty()) return st.word[0];
        }
        delay(5);
    }
}

// ---- generic list menu -----------------------------------------------------
static int runMenu(const char* title, const char* const* items, int n) {
    int sel = 0;
    for (;;) {
        header(title);
        for (int i = 0; i < n; ++i) {
            canvas.setTextColor(i == sel ? COL_HILITE : COL_FG, COL_BG);
            canvas.setCursor(4, 20 + i * 12);
            canvas.printf("%c %s", i == sel ? '>' : ' ', items[i]);
        }
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, canvas.height() - 10);
        canvas.print(";/. move  Enter ok  ` back");
        flush();

        char k = waitKey();
        if (k == '\n') return sel;
        if (k == '`')  return -1;
        if (k == ';' || k == 'e') sel = (sel - 1 + n) % n;   // up
        if (k == '.' || k == 's') sel = (sel + 1) % n;       // down
    }
}

// ---- wait for a tag, with a cancel path ------------------------------------
static bool waitForTag(TagInfo& tag, const char* prompt) {
    header("Present tag");
    canvas.setCursor(4, 24);
    canvas.print(prompt);
    canvas.setTextColor(COL_DIM, COL_BG);
    canvas.setCursor(4, canvas.height() - 10);
    canvas.print("` cancel");
    flush();

    for (;;) {
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            if (!M5Cardputer.Keyboard.keysState().word.empty() &&
                M5Cardputer.Keyboard.keysState().word[0] == '`')
                return false;
        }
        if (reader.poll(tag, 120)) return true;
        delay(10);
    }
}

// ---- pause until a key, show a status line ---------------------------------
static void pauseMsg(const String& msg, uint16_t color = COL_FG) {
    canvas.setTextColor(color, COL_BG);
    canvas.setCursor(4, canvas.height() - 22);
    canvas.print(msg);
    canvas.setTextColor(COL_DIM, COL_BG);
    canvas.setCursor(4, canvas.height() - 10);
    canvas.print("press any key");
    flush();
    waitKey();
}

// ============================================================================
//  Actions
// ============================================================================

// 1. Read & identify ---------------------------------------------------------
static void actScan() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold a 13.56MHz tag to the reader")) return;

    header("Tag identity");
    canvas.setCursor(4, 20);
    canvas.setTextColor(COL_OK, COL_BG);
    canvas.printf("UID (%d byte)\n", tag.uidLen);
    canvas.setTextColor(COL_FG, COL_BG);
    canvas.setCursor(4, 32);  canvas.print(hexBytes(tag.uid, tag.uidLen));
    canvas.setCursor(4, 48);  canvas.printf("Type: %s", tagKindName(tag.kind));
    pauseMsg("read ok", COL_OK);
}

// 2. Dump MIFARE Classic with default keys -----------------------------------
static void actDumpClassic() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold a MIFARE Classic tag")) return;
    if (tag.kind == nfc::TagKind::MifareUltralight) {
        header("Dump Classic");
        pauseMsg("looks like Ultralight, not Classic", COL_ERR);
        return;
    }

    const uint8_t blocks = (tag.kind == nfc::TagKind::MifareClassic4K) ? 256 : 64;
    const uint8_t sectors = (tag.kind == nfc::TagKind::MifareClassic4K) ? 40 : 16;

    header("Dump Classic");
    int line = 0;
    uint8_t okCount = 0, failCount = 0;

    for (uint8_t s = 0; s < sectors; ++s) {
        // Sector->first block: sectors 0..31 are 4 blocks, 32..39 are 16.
        uint8_t first = (s < 32) ? s * 4 : 128 + (s - 32) * 16;
        uint8_t foundKey[6]; bool keyB;

        if (!reader.authWithDefaults(tag, first, foundKey, keyB)) {
            ++failCount;
            continue;
        }
        uint8_t cnt = (s < 32) ? 4 : 16;
        for (uint8_t b = 0; b < cnt && first + b < blocks; ++b) {
            uint8_t data[16];
            if (reader.readBlock(first + b, data)) {
                ++okCount;
                Serial.printf("S%02u B%03u [%c:%s] %s\n", s, first + b,
                              keyB ? 'B' : 'A', hexBytes(foundKey, 6, 0).c_str(),
                              hexBytes(data, 16).c_str());
            }
        }
        // live progress on screen
        canvas.fillRect(0, 18, canvas.width(), canvas.height() - 18, COL_BG);
        canvas.setTextColor(COL_FG, COL_BG);
        canvas.setCursor(4, 22);
        canvas.printf("Sector %u/%u", s + 1, sectors);
        canvas.setCursor(4, 36);
        canvas.setTextColor(COL_OK, COL_BG);
        canvas.printf("blocks read: %u", okCount);
        canvas.setCursor(4, 50);
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.printf("sectors locked: %u", failCount);
        flush();
        (void)line;
    }

    canvas.setCursor(4, 70);
    canvas.setTextColor(COL_FG, COL_BG);
    canvas.print("Full dump on USB serial.");
    pauseMsg(okCount ? "dump complete" : "no sectors readable",
             okCount ? COL_OK : COL_ERR);
}

// 3. Read one Classic block (auth with defaults) -----------------------------
static uint8_t pickByte(const char* title, const char* label) {
    // Tiny numeric entry: type digits, Enter to accept.
    uint16_t val = 0;
    String buf;
    for (;;) {
        header(title);
        canvas.setCursor(4, 24);
        canvas.printf("%s: %s_", label, buf.c_str());
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, canvas.height() - 10);
        canvas.print("digits, Enter ok, ` back");
        flush();
        char k = waitKey();
        if (k == '\n') break;
        if (k == '`')  return 0xFF;  // cancel sentinel
        if (k >= '0' && k <= '9' && buf.length() < 3) {
            buf += k;
            val = buf.toInt();
        }
    }
    return (uint8_t)val;
}

static void actReadBlock() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold a MIFARE Classic tag")) return;

    uint8_t block = pickByte("Read block", "block #");
    if (block == 0xFF) return;

    uint8_t key[6]; bool keyB;
    if (!reader.authWithDefaults(tag, block, key, keyB)) {
        header("Read block");
        pauseMsg(reader.lastError(), COL_ERR);
        return;
    }
    uint8_t data[16];
    bool ok = reader.readBlock(block, data);

    header("Read block");
    canvas.setCursor(4, 20);
    canvas.printf("block %u  key %c", block, keyB ? 'B' : 'A');
    if (ok) {
        canvas.setCursor(4, 36);  canvas.print(hexBytes(data, 8));
        canvas.setCursor(4, 48);  canvas.print(hexBytes(data + 8, 8));
        pauseMsg("read ok", COL_OK);
    } else {
        pauseMsg(reader.lastError(), COL_ERR);
    }
}

// 4. Write one Classic block (own tag, explicit confirm) ---------------------
static bool enterHex16(uint8_t out[16]) {
    // Enter 32 hex chars. Backspace via Delete; Enter when 32 reached.
    String buf;
    for (;;) {
        header("Write: enter 16 bytes hex");
        canvas.setTextColor(COL_FG, COL_BG);
        canvas.setCursor(4, 20);  canvas.print(buf.substring(0, 16));
        canvas.setCursor(4, 32);  canvas.print(buf.substring(16));
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, canvas.height() - 10);
        canvas.printf("%d/32  Enter when full  ` back", buf.length());
        flush();
        char k = waitKey();
        if (k == '`') return false;
        if (k == '\n' && buf.length() == 32) break;
        bool hex = (k >= '0' && k <= '9') || (k >= 'a' && k <= 'f') ||
                   (k >= 'A' && k <= 'F');
        if (hex && buf.length() < 32) buf += (char)toupper(k);
        if (k == 0x08 && buf.length()) buf.remove(buf.length() - 1);  // bksp
    }
    for (int i = 0; i < 16; ++i)
        out[i] = strtol(buf.substring(i * 2, i * 2 + 2).c_str(), nullptr, 16);
    return true;
}

static void actWriteBlock() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold YOUR tag to write")) return;

    uint8_t block = pickByte("Write block", "block #");
    if (block == 0xFF) return;

    // Refuse block 0 (manufacturer) and sector trailers by default.
    bool trailer = ((block < 128) ? (block % 4 == 3) : (block % 16 == 15));
    if (block == 0 || trailer) {
        header("Write block");
        pauseMsg("block 0 / trailers blocked", COL_ERR);
        return;
    }

    uint8_t data[16];
    if (!enterHex16(data)) return;

    // Confirm screen — shows exactly what will be written where.
    header("Confirm write");
    canvas.setCursor(4, 20);
    canvas.printf("to block %u:", block);
    canvas.setCursor(4, 34);  canvas.print(hexBytes(data, 8));
    canvas.setCursor(4, 46);  canvas.print(hexBytes(data + 8, 8));
    canvas.setTextColor(COL_ERR, COL_BG);
    canvas.setCursor(4, canvas.height() - 10);
    canvas.print("y = WRITE   any other = cancel");
    flush();
    if (waitKey() != 'y') return;

    uint8_t key[6]; bool keyB;
    if (!reader.authWithDefaults(tag, block, key, keyB)) {
        header("Write block");
        pauseMsg(reader.lastError(), COL_ERR);
        return;
    }
    bool ok = reader.writeBlock(block, data);
    header("Write block");
    pauseMsg(ok ? "write ok" : reader.lastError(), ok ? COL_OK : COL_ERR);
}

// 5. Read NTAG / Ultralight pages --------------------------------------------
static void actReadPages() {
    TagInfo tag;
    if (!waitForTag(tag, "Hold an NTAG / Ultralight tag")) return;

    header("Pages 0-15");
    int y = 18;
    for (uint8_t p = 0; p < 16; ++p) {
        uint8_t data[4];
        if (!reader.readPage(p, data)) break;
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, y);  canvas.printf("%02u", p);
        canvas.setTextColor(COL_FG, COL_BG);
        canvas.setCursor(26, y); canvas.print(hexBytes(data, 4));
        Serial.printf("P%02u %s\n", p, hexBytes(data, 4).c_str());
        y += 10;
        if (y > canvas.height() - 14) break;
    }
    pauseMsg("pages on serial too", COL_OK);
}

// 6. Emulate an NDEF tag ------------------------------------------------------
//    Build a URI or text NDEF message and present it as a Type 4 tag until the
//    user backs out. Good for tapping with a phone to confirm the payload.
static bool enterText(const char* title, const char* label, String& out,
                      uint16_t maxLen) {
    String buf = out;
    for (;;) {
        header(title);
        canvas.setCursor(4, 22);
        canvas.printf("%s:", label);
        canvas.setCursor(4, 36);
        canvas.print(buf);
        canvas.print('_');
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, canvas.height() - 10);
        canvas.printf("%u/%u  Enter ok  ` back", buf.length(), maxLen);
        flush();

        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto st = M5Cardputer.Keyboard.keysState();
            if (st.enter) { out = buf; return true; }
            for (char c : st.word) {
                if (c == '`') return false;
                if (c == 0x08) { if (buf.length()) buf.remove(buf.length() - 1); }
                else if (buf.length() < maxLen && c >= 0x20 && c < 0x7F) buf += c;
            }
        }
        delay(5);
    }
}

static void actEmulate() {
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
        if (!enterText("Emulate text", "text", val, 180)) return;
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
        canvas.setTextColor(COL_OK, COL_BG);
        canvas.setCursor(4, 22);
        canvas.print(kind == 0 ? "https://" + val : val);
        canvas.setTextColor(COL_FG, COL_BG);
        canvas.setCursor(4, 40);
        canvas.print("Tap with a phone...");
        canvas.setCursor(4, 54);
        canvas.printf("reads: %u", reads);
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, canvas.height() - 10);
        canvas.print("` stop");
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
            pauseMsg(reader.lastError(), COL_ERR);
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
    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.setTextSize(1);
    canvas.setColorDepth(16);
    canvas.createSprite(M5Cardputer.Display.width(),
                        M5Cardputer.Display.height());
    canvas.setTextSize(1);
    Serial.begin(115200);

    header("Cardputer NFC");
    canvas.setCursor(4, 24);
    canvas.print("Starting PN532...");
    flush();

    if (!reader.begin()) {
        canvas.setTextColor(COL_ERR, COL_BG);
        canvas.setCursor(4, 40);
        canvas.print(reader.lastError());
        canvas.setTextColor(COL_DIM, COL_BG);
        canvas.setCursor(4, 56);
        canvas.print("SDA=G2 SCL=G1, 3V3, GND");
        flush();
        delay(4000);
    } else {
        canvas.setTextColor(COL_OK, COL_BG);
        canvas.setCursor(4, 40);
        canvas.print(reader.versionString());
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
    int choice = runMenu("Cardputer NFC", items, 6);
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
