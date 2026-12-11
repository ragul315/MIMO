# MIMO Bill of Materials (v1)

## Parts
| Part | Qty | Interface | ESP32-S3 pins | Notes |
|---|---|---|---|---|
| ESP32-S3 N8R8 board | 1 | — | — | 8 MB flash, 8 MB PSRAM. Avoid GPIO 33–37 (used by the octal PSRAM/flash). |
| Microphone (INMP441 assumed) | 1 | I2S RX | WS 5, SCK 6, SD 7 | L/R pin tied to GND |
| 0.96" OLED display (SSD1306) | 1 | I2C | SDA 8, SCL 9 | Address 0x3C |
| Speaker amplifier (MAX98357A) | 1 | I2S TX | BCLK 15, LRC 16, DIN 17 | Runs from the 3.7 V battery or 5 V. Feeds the speaker. |
| Speaker | 1 | from amplifier | none | Small 3 W speaker (matches the amplifier's output) |
| Volume up button | 1 | digital in | 10 | Input pull-up, LOW = pressed |
| Volume down button | 1 | digital in | 11 | Input pull-up, LOW = pressed |
| Power switch | 1 | hardware | none | Cuts the battery line; no GPIO |
| Battery (LiPo) | 1 | power | none | 1000–2000 mAh suggested |
| Charger with protection (TP4056 + DW01 protection) | 1 | power | none | USB-C or micro-USB charging, between battery and power switch |

## Still to check
1. **3.3 V regulator.** Many ESP32-S3 boards include one. Confirm the board accepts the battery voltage (3.0–4.2 V) on its input pin, or add a regulator.
2. **Talk trigger.** The firmware uses both volume buttons held together. If that feels awkward, add a fifth button and tell me its GPIO pin.
3. **Battery level (optional).** Two resistors as a voltage divider from the battery to an ADC pin (e.g. GPIO 1). Not in the firmware yet.
4. **Microphone model.** The firmware assumes an INMP441. Confirm it's the part you bought.

## Power chain
USB-C → charger board (charges the cell, with protection) → battery → power switch → 3.3 V regulator (on the ESP32 board) → ESP32-S3, OLED, microphone. The amplifier takes power straight from the battery or 5 V.

The charger's battery terminals go to the cell. Its output goes through the power switch, so switching off cuts power to everything except the charger input.
