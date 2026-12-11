# MIMO desk simulator (Windows)

Runs the MIMO device logic on the PC, with a window that draws the 128x64 OLED, the two volume
buttons, the serial console and the sound. No board needed.

```
cd trial\simulator
..\.venv\Scripts\python.exe mimo_sim.py        # the window
..\.venv\Scripts\python.exe test_simulator.py  # 33 tests, no window, no mic
```

## Controls
| Input | Does |
|---|---|
| say **"MIMO ..."** | wake word. The PC microphone is listening all the time (like the device). Speech with the wake word goes to the cloud: `MIMO what time is it` answers at once; `MIMO` alone, then the command in the next 6 s |
| `u` (hold) | volume up button |
| `d` (hold) | volume down button |
| console box + Enter | any device command: `help`, `timer 90`, `focus 25`, `remind 19:30 call mum`, `a stretch`, `k`, `vol 7`, `eyes 1`, `listen off`, `listen on`, `status` |
| Esc | quit |

The Space key and the TALK/say boxes are gone: the wake word replaces them. The window needs the
microphone to be free; if another app holds it, the log shows `EV ERROR microphone unavailable`.
Keys go to the device only while the console box does not have the keyboard.

## What it mirrors
- `device_core.py` follows `phase3-firmware` (`mimo.ino`, `logic.h`, `jobs.h`, `store.h`): the same constants,
  the same command parser, the same reminder/alarm/focus rules, the same eye animation with the same
  random sequence, the same debounced buttons and the same screen layout.
- Serial events are printed as `EV ...` lines in the log, the same lines the device prints, so
  `tools/serial_visualizer.py --file` can replay a saved log.
- Cloud: the same Groq (reply) and Gemini (speech) calls, with the keys from `trial/.env`.
- Speech streams: the reply audio is played as it arrives (waveOut), like the device. Alarm and chime are the same tones.
- The mic is ignored while the device is speaking, so it does not hear its own voice.
- Settings are kept in `simulator/state/mimo_sim_state.json` (stands in for the device's flash).

## Differences from the device (on purpose or not yet)
- **Microphone:** the PC microphone is read with waveIn (16 kHz mono) and fed to the same voice
  activity and wake-word pipeline as the device. Speaking, room noise and the PC's own sound
  can differ from the board's INMP441 mic, so tune `VAD_*` in `device_core.py` if needed.
- **Font:** the text uses Courier, not the OLED's 5x7 font, so line lengths look a little different.
- **Gemini speech:** the key in `trial/.env` is currently rejected by Gemini. The log shows
  `EV ERROR speech`, and the device plays a chime instead, the same as on the board.
- **Not simulated:** Wi-Fi, the setup portal, OTA, the web endpoints, the break-monitor link and the
  real timing of the I2S audio. The clips need uploading (`tools/upload_clips.py`), or
  `gen_offline_clips.py` once Gemini works. Without clips the log shows `EV ERROR clip missing`.
- **Threads:** cloud calls run in threads, like the device's net task. The timing of the replies depends on the network.
