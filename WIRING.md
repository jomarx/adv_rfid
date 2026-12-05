# Wiring: PN532 → Cardputer (I²C)

How to connect a PN532 13.56 MHz reader to the Cardputer's Grove port. This is
the one thing the community docs don't cover cleanly, so it's worth getting
exactly right.

> **Using an M5Stack RFID 2 unit instead?** It plugs straight into the Grove
> port with its own cable. There are no mode switches to set. The firmware
> finds it automatically at I²C address 0x28. Skip to §5 if it isn't detected.
> Note that the RFID 2 can read and write tags but can't emulate one.

> **Verify against your own board before powering on.** The pin *functions*
> below are from M5Stack's pinout; the physical Grove wire colours can vary by
> cable batch. A 30-second continuity check with a multimeter beats a fried
> module.

---

## 1. The Cardputer Grove port (ADV)

On the **Cardputer ADV** the Grove (HY2.0-4P) port is a **`PORT.CUSTOM`** port,
not a dedicated I²C port. Its four pins are:

| Grove wire | Function | ESP32-S3 GPIO | Default role |
|:--:|:--:|:--:|:--|
| ⚫ Black | **GND** | — | ground |
| 🔴 Red | **5V** | — | power out (regulated 5 V) |
| 🟡 Yellow | **G2** | GPIO2 | UART by default → we use as **I²C SDA** |
| ⚪ White | **G1** | GPIO1 | UART by default → we use as **I²C SCL** |

Two things that trip people up:

- **The Grove pins default to UART.** There is no hardware I²C peripheral bound
  to them out of the box — the firmware re-tasks GPIO1/GPIO2 as a software/second
  I²C bus. That's exactly what `nfc_tool.cpp` does:
  `Wire.begin(/*SDA=*/2, /*SCL=*/1)`. The ESP32-S3 I²C controller can live on
  almost any GPIO, so the "G1/G2 are UART" label doesn't matter — we just assign
  them.
- **The internal I²C bus (G8 = SDA, G9 = SCL) is NOT the Grove port.** That bus
  drives the keyboard controller and the IMU. Do **not** hang the PN532 off it.

> The original **Cardputer v1.1** exposes the same G1/G2 on its Grove port, so
> the wiring is identical. (Its Grove VCC is also on the red wire — confirm 5 V
> vs 3.3 V on your unit.)

---

## 2. PN532 module: set it to I²C mode

PN532 breakouts can run I²C, SPI, or HSU/UART. You must select **I²C**:

- **Blue "PN532 V3 / NFC HAT" board** (most common, has a slide-switch pair):
  set the two DIP/selector switches to **SEL0 = 1 (ON), SEL1 = 0 (OFF)**.
- **Red Elechouse PN532 V3** board: set the onboard DIP block to I²C per the
  silkscreen (SET0 = ON / SET1 = OFF on most revisions).

If the reader is never found at boot, a wrong mode switch is the #1 cause.

---

## 3. Connections

```
   PN532 module                 Cardputer Grove (HY2.0-4P)
  ┌───────────────┐            ┌──────────────────────────┐
  │ VCC ──────────┼────🔴 Red──┤ 5V    (regulated)         │
  │ GND ──────────┼────⚫ Blk──┤ GND                        │
  │ SDA ──────────┼────🟡 Yel──┤ G2 / GPIO2   (I²C SDA)     │
  │ SCL ──────────┼────⚪ Wht──┤ G1 / GPIO1   (I²C SCL)     │
  └───────────────┘            └──────────────────────────┘
```

| PN532 pin | → | Grove wire | Notes |
|:--|:--:|:--|:--|
| VCC | → | 🔴 5V | Blue V3 and red Elechouse boards regulate 5 V down to 3.3 V on-board; their I²C pull-ups sit on the 3.3 V rail, so SDA/SCL idle at a **3.3 V-safe** level for the ESP32-S3. If your board is 3.3 V-only, power it from a 3V3 pin instead. |
| GND | → | ⚫ GND | common ground — required |
| SDA | → | 🟡 G2 (GPIO2) | matches `PIN_SDA = 2` |
| SCL | → | ⚪ G1 (GPIO1) | matches `PIN_SCL = 1` |

**Logic levels:** ESP32-S3 GPIOs are **not 5 V-tolerant**. Only connect SDA/SCL
to a PN532 board whose I²C lines sit at 3.3 V (all the common breakouts do,
because their pull-ups reference the on-board 3.3 V regulator). Never feed raw
5 V into G1/G2.

If you wire the PN532 to different pins, change `PIN_SDA` / `PIN_SCL` at the top
of [`include/nfc_tool.h`](include/nfc_tool.h) to match.

---

## 4. Photos

Drop real photos into `images/` and they'll render here:

<!-- Replace these placeholders with your own photos. -->

**PN532 mode switches set to I²C:**

![PN532 I2C mode switches](images/pn532-i2c-switches.jpg)

**Assembled: PN532 plugged into the Cardputer Grove port:**

![PN532 wired to Cardputer Grove port](images/cardputer-pn532-assembled.jpg)

Suggested shots:
1. Close-up of the PN532 DIP/slide switches in the I²C position.
2. The Grove connector seated in the Cardputer, cable colours visible.
3. (optional) A tag on the antenna with the "Scan / identify" screen showing a
   UID — good hero image for the repo.

---

## 5. Troubleshooting

| Symptom | Likely cause / fix |
|:--|:--|
| `No NFC reader found` at boot | Wrong I²C mode on the module; SDA/SCL swapped; no common GND; dead 5 V. Check the mode switch first. |
| Found, but reads are flaky / intermittent | I²C over a long Grove ribbon is noisy. Use short jumper wires, drop `Wire.setClock()` (already 100 kHz), keep leads < 15 cm. |
| UID reads but every sector is "locked" | Normal — the tag isn't using default keys. The dump only tries the six public factory keys. |
| Serial dump shows nothing on USB-C | Make sure the ADV env built with `-DARDUINO_USB_CDC_ON_BOOT=1` (it does by default) and open the monitor at 115200. |
| SDA/SCL seem reversed | Swap the yellow/white wires, or just swap `PIN_SDA`/`PIN_SCL` — the controller doesn't care which GPIO is which. |

---

## Sources

- M5Stack Cardputer-Adv docs — <https://docs.m5stack.com/en/core/Cardputer-Adv>
- M5Stack Grove interface guide — <https://docs.m5stack.com/en/learn/interface/grove>
- PN532 I²C mode (Adafruit) — <https://learn.adafruit.com/adafruit-pn532-rfid-nfc/breakout-wiring>
