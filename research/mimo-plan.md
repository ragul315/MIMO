# MIMO Build Plan

## Approach: prototype the brain first, then the body

**Phase 0: Python prototype on the PC (₹0, about a day of work)**
- Mic -> Groq Whisper (speech to text)
- Text -> GPT-OSS 20B (reply plus emotion label, returned as JSON)
- Reply -> ElevenLabs or Google TTS (speech)
- Face -> pygame window showing eyes and blinking
Tests Tamil/English r , we need wake word, buttons for volume, ota update , ecognition, reply quality, personality prompt, latency, free-tier limits, and the JSON format the ESP32 will use later.

**Phase 1: Firmware on a simulator (₹0)**
Wokwi simulates an ESP32-S3 with SSD1306 OLED and touch button. Check eye animation and touch code. Verify whether Wokwi simulates I2S mics, I2S amps, and Wi-Fi HTTPS (not yet verified).

**Phase 2: Cheap core parts (about ₹1,000–₹1,300)**
- ESP32-S3 N8R8 board
- 0.96" OLED
- TTP223 touch sensor
Test face, blinking, and touch on real hardware.

**Phase 3: Audio parts (about ₹300–₹500 more)**
- INMP441 microphone
- MAX98357A amplifier and 3W speaker
- 5V 2A supply
Test recording to memory and playing stored sounds.

**Phase 4: Cloud connection**
Port the Phase 0 pipeline to ESP32: Wi-Fi, then HTTPS to Whisper, LLM, and TTS. Test one step at a time; measure heap and latency.

Each phase ends with something testable. Stopping after Phase 0 is a valid outcome if the AI conversation isn't worth building.
