# MIMO Requirements (decided)

## Decisions
- **Wake word:** "MIMO" (custom ESP-SR WakeNet model, trained later).
- **Offline:** Option B. When Wi-Fi or the internet is unavailable, MIMO plays pre-recorded replies in its own voice (for example "I can't reach the internet right now") and shows a sad face. No on-device language model.
- **Power:** battery powered. Needs a LiPo cell, a charger board with protection, and a 3.3 V regulator path. Decide the battery size before buying the board (a 1000–2000 mAh cell is a reasonable starting point).
- **Languages:** English, Tamil, Telugu, Malayalam.

## Software requirements
1. **Wake word.** Device listens locally and only sends audio to the cloud after "MIMO" is heard.
2. **OTA updates.** Two app partitions (`ota_0`, `ota_1`) with rollback to the last working firmware. Firmware downloaded over HTTPS and checked before flashing. Partition table must be set before the first release.
3. **First-time Wi-Fi setup.** Hold the button for 5 seconds (or boot with no saved network) to start the `MIMO-Setup` access point. A phone connects and enters the home Wi-Fi name and password, which are saved in NVS.
4. **Conversation reset.** After 180 seconds with no interaction, the chat history is cleared before the next request.
5. **Offline fallback.** If a request fails because there's no network, play a canned reply from flash and show the sad face.

## Hardware notes
- Battery adds a charger and protection board to the Phase 2 shopping list.
- Wi-Fi and speech bursts draw most of the power, so measure battery life in Phase 4.

## Related
- Phase plan: [[mimo-plan]]
- Phase 0 prototype: `trial/phase0/mimo.py`
- Phase 1 firmware: `trial/phase1-wokwi/sketch.ino`
