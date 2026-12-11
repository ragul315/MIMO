# MIMO Phase 2 firmware (ESP32-S3)

Arduino sketch: open `mimo.ino` in the Arduino IDE (or `arduino-cli`), with the other `.h` files in the same folder.

## Libraries (Arduino Library Manager)
- Adafruit GFX Library
- Adafruit SSD1306
- ArduinoJson (v7)

Board: "ESP32S3 Dev Module" from the ESP32 by Espressif Arduino core (3.x). Enable **PSRAM: OPI** in the board settings (the N8R8 board has 8 MB PSRAM). Enable **Partition scheme: OTA (2MB APP / 2MB OTA)** or another scheme with `ota_0` and `ota_1`.

## First use
1. Flash the sketch.
2. On first boot MIMO starts the `MIMO-Setup` access point (password `mimosetup`).
3. Connect a phone to it, open http://192.168.4.1, and enter the Wi-Fi name and password, the Groq key and the Gemini key.
4. MIMO restarts, connects, and is ready.
5. Hold both volume buttons together to talk, release to send. Tap volume up or down to change the volume (saved to flash).
6. To re-run setup, hold both volume buttons while powering on.

Parts list and the speaker amplifier, charger and other gaps are in `research/mimo-bom.md`.

## Before the first real release
- Set `OTA_MANIFEST_URL` in `config.h` and bump `FW_VERSION` with each build.
- Replace `setInsecure()` with pinned root certificates in `cloud.h` and `ota.h`.
- Add a per-device setup password (the shared one is on the device label, so anyone nearby can reconfigure it).

## Known gaps (this is a first draft)
- **Not compiled or run on hardware.** It was written from the Phase 0 design and the Wokwi sketch. Expect compile fixes and tuning the first time.
- **Wake word** is not implemented. The button is used for talking until an ESP-SR model is trained.
- **Offline audio** is not embedded yet. The offline path only shows text on the screen. Pre-recorded clips need generating with Gemini TTS once the key works.
- **Audio pins and I2S settings** must be checked against the INMP441 and MAX98357A datasheets once the parts arrive.
- **Memory:** the Gemini TTS response is handled as a string, which may need PSRAM-backed buffers if it is too large. Test with a long reply.
