// ============================================================================
//  mfrc522_i2c.cpp  -  MFRC522 / WS1850S driver (see mfrc522_i2c.h).
//  Register map and command flow follow the NXP MFRC522 datasheet.
// ============================================================================
#include "mfrc522_i2c.h"

namespace nfc {

namespace {
// Registers
constexpr uint8_t CommandReg    = 0x01;
constexpr uint8_t ComIrqReg     = 0x04;
constexpr uint8_t ErrorReg      = 0x06;
constexpr uint8_t Status2Reg    = 0x08;
constexpr uint8_t FIFODataReg   = 0x09;
constexpr uint8_t FIFOLevelReg  = 0x0A;
constexpr uint8_t ControlReg    = 0x0C;
constexpr uint8_t BitFramingReg = 0x0D;
constexpr uint8_t CollReg       = 0x0E;
constexpr uint8_t ModeReg       = 0x11;
constexpr uint8_t TxModeReg     = 0x12;
constexpr uint8_t RxModeReg     = 0x13;
constexpr uint8_t TxControlReg  = 0x14;
constexpr uint8_t TxASKReg      = 0x15;
constexpr uint8_t ModWidthReg   = 0x24;
constexpr uint8_t RFCfgReg      = 0x26;
constexpr uint8_t TModeReg      = 0x2A;
constexpr uint8_t TPrescalerReg = 0x2B;
constexpr uint8_t TReloadRegH   = 0x2C;
constexpr uint8_t TReloadRegL   = 0x2D;
constexpr uint8_t VersionReg    = 0x37;

// Chip commands
constexpr uint8_t CMD_IDLE       = 0x00;
constexpr uint8_t CMD_MFAUTHENT  = 0x0E;
constexpr uint8_t CMD_TRANSCEIVE = 0x0C;
constexpr uint8_t CMD_SOFTRESET  = 0x0F;

// Tag commands
constexpr uint8_t PICC_WUPA  = 0x52;
constexpr uint8_t PICC_HLTA  = 0x50;
constexpr uint8_t PICC_READ  = 0x30;
constexpr uint8_t PICC_WRITE = 0xA0;
constexpr uint8_t PICC_UL_WRITE = 0xA2;
}  // namespace

// ---- low-level I2C ---------------------------------------------------------
void Mfrc522I2C::writeReg(uint8_t reg, uint8_t val) {
    _wire.beginTransmission(_addr);
    _wire.write(reg);
    _wire.write(val);
    _wire.endTransmission();
}

void Mfrc522I2C::writeReg(uint8_t reg, const uint8_t* buf, uint8_t len) {
    _wire.beginTransmission(_addr);
    _wire.write(reg);
    _wire.write(buf, len);
    _wire.endTransmission();
}

uint8_t Mfrc522I2C::readReg(uint8_t reg) {
    uint8_t v = 0;
    readReg(reg, &v, 1);
    return v;
}

void Mfrc522I2C::readReg(uint8_t reg, uint8_t* buf, uint8_t len) {
    _wire.beginTransmission(_addr);
    _wire.write(reg);
    _wire.endTransmission();
    _wire.requestFrom(_addr, len);
    for (uint8_t i = 0; i < len; ++i)
        buf[i] = _wire.available() ? _wire.read() : 0;
}

// ---- bring-up --------------------------------------------------------------
bool Mfrc522I2C::begin(uint8_t addr) {
    _addr = addr;
    _wire.beginTransmission(_addr);
    if (_wire.endTransmission() != 0) return false;   // no ACK at this address

    writeReg(CommandReg, CMD_SOFTRESET);
    uint32_t t0 = millis();
    delay(50);
    while ((readReg(CommandReg) & 0x10) && millis() - t0 < 200) delay(5);  // PowerDown bit

    _version = readReg(VersionReg);
    if (_version == 0x00 || _version == 0xFF) return false;

    writeReg(TxModeReg, 0x00);
    writeReg(RxModeReg, 0x00);
    writeReg(ModWidthReg, 0x26);
    // Timer: auto-start, ~25 ms timeout for every transceive.
    writeReg(TModeReg, 0x80);
    writeReg(TPrescalerReg, 0xA9);
    writeReg(TReloadRegH, 0x03);
    writeReg(TReloadRegL, 0xE8);
    writeReg(TxASKReg, 0x40);   // 100% ASK
    writeReg(ModeReg, 0x3D);    // CRC preset 0x6363
    writeReg(RFCfgReg, 0x70);   // max receiver gain

    uint8_t tx = readReg(TxControlReg);
    if ((tx & 0x03) != 0x03) writeReg(TxControlReg, tx | 0x03);  // antenna on
    return true;
}

// ---- core exchange ---------------------------------------------------------
Mfrc522I2C::Status Mfrc522I2C::communicate(uint8_t cmd, uint8_t waitIrq,
                                           const uint8_t* send, uint8_t sendLen,
                                           uint8_t* back, uint8_t* backLen,
                                           uint8_t* validBits) {
    const uint8_t txLastBits = validBits ? *validBits : 0;

    writeReg(CommandReg, CMD_IDLE);
    writeReg(ComIrqReg, 0x7F);          // clear all IRQ flags
    writeReg(FIFOLevelReg, 0x80);       // flush FIFO
    writeReg(FIFODataReg, send, sendLen);
    writeReg(BitFramingReg, txLastBits);
    writeReg(CommandReg, cmd);
    if (cmd == CMD_TRANSCEIVE) setBits(BitFramingReg, 0x80);  // StartSend

    const uint32_t t0 = millis();
    for (;;) {
        uint8_t irq = readReg(ComIrqReg);
        if (irq & waitIrq) break;
        if (irq & 0x01) return Status::Timeout;          // chip timer fired
        if (millis() - t0 > 60) return Status::Timeout;  // safety net
    }

    const uint8_t err = readReg(ErrorReg);
    if (err & 0x13) return Status::Error;   // BufferOvfl | ParityErr | ProtocolErr

    if (back && backLen) {
        uint8_t n = readReg(FIFOLevelReg);
        if (n > *backLen) return Status::Error;
        *backLen = n;
        if (n) readReg(FIFODataReg, back, n);
        if (validBits) *validBits = readReg(ControlReg) & 0x07;
    }
    if (err & 0x08) return Status::Collision;
    return Status::Ok;
}

Mfrc522I2C::Status Mfrc522I2C::transceive(const uint8_t* send, uint8_t sendLen,
                                          uint8_t* back, uint8_t* backLen,
                                          uint8_t* validBits, bool checkCrc) {
    uint8_t vb = validBits ? *validBits : 0;
    Status st = communicate(CMD_TRANSCEIVE, 0x30, send, sendLen, back, backLen, &vb);
    if (validBits) *validBits = vb;
    if (st != Status::Ok) return st;

    if (checkCrc && back && backLen) {
        if (*backLen == 1 && vb == 4) return Status::Nak;
        if (*backLen < 3 || vb != 0) return Status::CrcWrong;
        uint8_t crc[2];
        crcA(back, *backLen - 2, crc);
        if (back[*backLen - 2] != crc[0] || back[*backLen - 1] != crc[1])
            return Status::CrcWrong;
    }
    return Status::Ok;
}

void Mfrc522I2C::crcA(const uint8_t* data, uint8_t len, uint8_t out[2]) {
    uint16_t crc = 0x6363;
    for (uint8_t i = 0; i < len; ++i) {
        uint8_t b = data[i] ^ (uint8_t)(crc & 0xFF);
        b ^= b << 4;
        crc = (crc >> 8) ^ ((uint16_t)b << 8) ^ ((uint16_t)b << 3) ^ (b >> 4);
    }
    out[0] = crc & 0xFF;
    out[1] = crc >> 8;
}

// ---- ISO14443A -------------------------------------------------------------
bool Mfrc522I2C::wakeA(uint16_t& atqa) {
    clearBits(CollReg, 0x80);
    const uint8_t cmd = PICC_WUPA;
    uint8_t back[2], bl = sizeof(back), vb = 7;   // short frame: 7 bits
    if (transceive(&cmd, 1, back, &bl, &vb) != Status::Ok || bl != 2 || vb != 0)
        return false;
    atqa = back[0] | (back[1] << 8);
    return true;
}

bool Mfrc522I2C::select(uint8_t uid[10], uint8_t& uidLen, uint16_t& atqa,
                        uint8_t& sak) {
    stopCrypto();
    // A tag still ACTIVE from the last session ignores the first WUPA and
    // drops to IDLE, so give it a second chance.
    if (!wakeA(atqa) && !wakeA(atqa)) return false;

    static const uint8_t SEL[3] = {0x93, 0x95, 0x97};
    uidLen = 0;
    for (uint8_t level = 0; level < 3; ++level) {
        // Anticollision: ask for the full 4 UID bytes + BCC.
        clearBits(CollReg, 0x80);
        uint8_t ac[2] = {SEL[level], 0x20};
        uint8_t cl[5], bl = sizeof(cl), vb = 0;
        if (transceive(ac, 2, cl, &bl, &vb) != Status::Ok || bl != 5) return false;
        if ((cl[0] ^ cl[1] ^ cl[2] ^ cl[3]) != cl[4]) return false;   // BCC

        // SELECT this cascade level.
        uint8_t sf[9] = {SEL[level], 0x70, cl[0], cl[1], cl[2], cl[3], cl[4]};
        crcA(sf, 7, sf + 7);
        uint8_t resp[3], rl = sizeof(resp);
        vb = 0;
        if (transceive(sf, 9, resp, &rl, &vb, true) != Status::Ok || rl != 3)
            return false;
        sak = resp[0];

        if (sak & 0x04) {                 // cascade bit: UID not complete
            memcpy(uid + uidLen, cl + 1, 3);   // cl[0] is the 0x88 cascade tag
            uidLen += 3;
        } else {
            memcpy(uid + uidLen, cl, 4);
            uidLen += 4;
            return true;
        }
    }
    return false;
}

void Mfrc522I2C::haltA() {
    uint8_t f[4] = {PICC_HLTA, 0x00};
    crcA(f, 2, f + 2);
    transceive(f, 4, nullptr, nullptr);   // a halted tag doesn't answer
}

// ---- MIFARE ----------------------------------------------------------------
bool Mfrc522I2C::auth(bool keyB, uint8_t block, const uint8_t key[6],
                      const uint8_t uid4[4]) {
    uint8_t f[12] = {(uint8_t)(keyB ? 0x61 : 0x60), block};
    memcpy(f + 2, key, 6);
    memcpy(f + 8, uid4, 4);
    if (communicate(CMD_MFAUTHENT, 0x10, f, sizeof(f), nullptr, nullptr, nullptr)
            != Status::Ok)
        return false;
    return readReg(Status2Reg) & 0x08;    // MFCrypto1On
}

void Mfrc522I2C::stopCrypto() { clearBits(Status2Reg, 0x08); }

bool Mfrc522I2C::read16(uint8_t blockOrPage, uint8_t out[16]) {
    uint8_t f[4] = {PICC_READ, blockOrPage};
    crcA(f, 2, f + 2);
    uint8_t back[18], bl = sizeof(back), vb = 0;
    if (transceive(f, 4, back, &bl, &vb, true) != Status::Ok || bl != 18)
        return false;
    memcpy(out, back, 16);
    return true;
}

// Send `frame` (CRC appended here) and expect a 4-bit ACK (0xA).
bool Mfrc522I2C::writeWithAck(const uint8_t* frame, uint8_t len) {
    uint8_t f[20];
    memcpy(f, frame, len);
    crcA(f, len, f + len);
    uint8_t back[1], bl = sizeof(back), vb = 0;
    if (transceive(f, len + 2, back, &bl, &vb) != Status::Ok) return false;
    return bl == 1 && vb == 4 && (back[0] & 0x0F) == 0x0A;
}

bool Mfrc522I2C::write16(uint8_t block, const uint8_t data[16]) {
    const uint8_t cmd[2] = {PICC_WRITE, block};
    if (!writeWithAck(cmd, 2)) return false;
    return writeWithAck(data, 16);
}

bool Mfrc522I2C::write4(uint8_t page, const uint8_t data[4]) {
    uint8_t f[6] = {PICC_UL_WRITE, page};
    memcpy(f + 2, data, 4);
    return writeWithAck(f, 6);
}

}  // namespace nfc
