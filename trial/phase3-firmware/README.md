# MIMO Phase 3 firmware (ESP32-S3)

Builds on Phase 2 (setup portal, cloud pipeline, OTA) and adds:

| Feature | Where | Notes |
|---|---|---|
| Reminders, alarm, focus timer, spoken | `mimo.ino`, `store.h`, `jobs.h` | Stored in flash (NVS). Spoken with Gemini TTS, or a chime when offline. |
| Break alert (PC monitor) | `tools/break_monitor.py` | Settings in `break_monitor.json`, command-line options win. |
| Eye engine | `logic.h` (animation, geometry), `eyes.h` (drawing) | Spring motion, double blinks, glances, moods, three styles. |
| Offline clips in flash | `web.h` (`/clip`), `jobs.h`, `tools/upload_clips.py` | Clips go to `/clips/*.wav` (LittleFS), no rebuild needed. |
| Non-blocking audio | `jobs.h`, `audio.h` | Audio task plays, records and can be interrupted. Net task does the cloud calls. The main loop never waits. |
| Serial events | `mimo.ino` (`EV` lines), `tools/serial_visualizer.py` | Live text dashboard, or replay a saved log. |

## Controls
- Volume up / down: one step each (saved to flash).
- Both buttons held: talk. Release to send.
- Both held at boot for 5 s: setup portal.

## Commands (serial console at 115200, or `GET /cmd?c=...&token=...`)
```
a TEXT | k                  break alert until cleared
focus [N|stop]              focus timer (default 15 min), spoken when done
remind HH:MM TEXT           add a reminder (up to 5), spoken when it fires
reminders | del N           list / remove
alarm HH:MM | alarm off     alarm with a tone
vol N | mood NAME | eyes 0-2 | play NAME | status | help
```
The device token is printed on the serial console at boot. Web routes that change anything need `token=`.

## Tools (PC)
```
python tools/break_monitor.py --dry-run          # check settings, sends nothing
python tools/break_monitor.py                    # uses break_monitor.json if present
python tools/serial_visualizer.py --port COM7    # live dashboard
python tools/upload_clips.py --check clips/*.wav
python tools/upload_clips.py --http 192.168.1.50 --token TOKEN clips/*.wav
python tools/gen_offline_clips.py                # needs GEMINI_API_KEY in trial/.env
```

## Tests
- `tests/run_in_docker.sh`: host tests for `logic.h` (reminders, timer, commands, eye animation, audio maths).
- `python tools/test_break_monitor.py` and `python tools/test_tools.py`.

## Build
Arduino core 3.x / 4.x, libraries: Adafruit GFX, Adafruit SSD1306, ArduinoJson. Board: ESP32S3 Dev Module, PSRAM: OPI, Flash 8 MB, partition scheme `default_8MB` (it has an ~1.5 MB `spiffs` partition for the clips; check the label on your core version).

## Not tested yet
- Nothing has run on the real board. Audio, buttons, display, Wi-Fi, the setup portal, OTA and battery are untested.
- Gemini speech needs a working `GEMINI_API_KEY`; the offline clips need one too.
- Certificates are not verified (`setInsecure`), as in Phase 2. Fix before release.
- The break monitor's Windows idle timer is only checked with `--dry-run` and unit tests.
