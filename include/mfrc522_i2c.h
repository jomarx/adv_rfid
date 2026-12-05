// ============================================================================
//  mfrc522_i2c.h  -  Minimal MFRC522-family reader driver over I2C.
//
//  Covers the MFRC522 and its register-compatible clones, including the
//  WS1850S in the M5Stack "RFID 2" unit (I2C address 0x28). Only what this
//  tool needs: wake/select an ISO14443A tag (4/7/10-byte UID, ATQA + SAK),
//  MIFARE Classic auth/read/write, Ultralight/NTAG page write, and HALT.
//  The chip cannot act as a card, so there is no emulation here.
// ============================================================================
#pragma once

#include <Arduino.h>
#include <Wire.h>

namespace nfc {

class Mfrc522I2C {
public:
    enum class Status : uint8_t { Ok, Timeout, Error, Collision, CrcWrong, Nak };

    explicit Mfrc522I2C(TwoWire& wire = Wire) : _wire(wire) {}

    // Probe `addr`, soft-reset and configure the chip, turn the antenna on.
    // Returns false if nothing sensible answers. Wire must already be begun.
    bool begin(uint8_t addr = 0x28);

    uint8_t version() const { return _version; }

    // Wake (WUPA) and fully select one tag. Fills uid/uidLen (4, 7 or 10),
    // ATQA and SAK. Ends any previous crypto session first.
    bool select(uint8_t uid[10], uint8_t& uidLen, uint16_t& atqa, uint8_t& sak);

    // MIFARE Classic. `uid4` = the 4 UID bytes used in the auth handshake.
    bool auth(bool keyB, uint8_t block, const uint8_t key[6], const uint8_t uid4[4]);
    void stopCrypto();

    // 0x30 READ: 16 bytes (one Classic block, or four Ultralight pages).
    bool read16(uint8_t blockOrPage, uint8_t out[16]);
    // 0xA0 WRITE: one 16-byte Classic block.
    bool write16(uint8_t block, const uint8_t data[16]);
    // 0xA2 WRITE: one 4-byte Ultralight/NTAG page.
    bool write4(uint8_t page, const uint8_t data[4]);

    void haltA();

private:
    TwoWire& _wire;
    uint8_t  _addr = 0x28;
    uint8_t  _version = 0;

    void    writeReg(uint8_t reg, uint8_t val);
    void    writeReg(uint8_t reg, const uint8_t* buf, uint8_t len);
    uint8_t readReg(uint8_t reg);
    void    readReg(uint8_t reg, uint8_t* buf, uint8_t len);
    void    setBits(uint8_t reg, uint8_t mask)   { writeReg(reg, readReg(reg) | mask); }
    void    clearBits(uint8_t reg, uint8_t mask) { writeReg(reg, readReg(reg) & ~mask); }

    Status communicate(uint8_t cmd, uint8_t waitIrq,
                       const uint8_t* send, uint8_t sendLen,
                       uint8_t* back, uint8_t* backLen, uint8_t* validBits);
    Status transceive(const uint8_t* send, uint8_t sendLen,
                      uint8_t* back, uint8_t* backLen,
                      uint8_t* validBits = nullptr, bool checkCrc = false);
    bool   wakeA(uint16_t& atqa);
    bool   writeWithAck(const uint8_t* frame, uint8_t len);

    static void crcA(const uint8_t* data, uint8_t len, uint8_t out[2]);
};

}  // namespace nfc
