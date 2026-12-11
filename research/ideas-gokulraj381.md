# Ideas from github.com/gokulraj381 for MIMO (from the full source)

Source: `research/gokul-repos/` (11 repos, cloned 2026-12-06). Every text source file was read:
the Arduino/PlatformIO firmware, the PC tools, the web pages and the READMEs. Skipped: binary
data (the 1.9 MB person-detection model, STL models, images, book texts, font tables) and
duplicate copies (`Reed/arduino/*.ino`, `spidy/arduino/*.ino`, which mirror `src/main.cpp`).

**MIMO parts:** ESP32-S3 N8R8, 0.96" SSD1306 OLED (128x64 mono), INMP441 mic, MAX98357A amp +
speaker, two volume buttons, LiPo battery + charger, power switch. **No IMU, touch sensor, camera
or e-paper.** Ideas are grouped by whether they need new hardware.

---

## A. Works with the current parts

### A1. Usage quota dashboard, burn rate and Telegram alert (Claude-usage-monitor)
- The code reads rate-limit headers from every API response (`doPoll()`: `http.collectHeaders()`,
  then `http.header(name)`).
- It keeps 24 hours of history in a 144-slot ring buffer (10 minutes per slot), saved to LittleFS
  (`recordSample()`, `saveHistory()`).
- Burn rate: it looks back up to 2 hours, works out % per minute and shows "full in 1h20m"
  (`burnEstimate()`).
- Telegram alert at 90%, re-armed only below 80% so it doesn't repeat (`checkAlert()`).
- **For MIMO:** show Groq's remaining requests on the OLED, and count Gemini requests ourselves,
  since Gemini doesn't send limit headers. Groq's header names still need checking in its docs.

### A2. Reminders, alarm and focus timer, spoken by MIMO (Nico-DeskBuddy)
- Alarm: a tone generated in code, alternating 800 Hz / 1200 Hz (`playAlarmTone()`).
- Reminders: up to 5 entries, checked against NTP time every loop (`loop()`).
- Work mode: a 15-minute countdown, then a break chime built from sine waves (`playBreakChime()`).
- **Gaps to avoid:** reminders live only in RAM and are lost on reboot; the Wi-Fi password is
  hard-coded in the source.
- **For MIMO:** store reminders in NVS, speak them with MIMO's voice, and keep the password in the
  setup portal.

### A3. PC break monitor (Reed and spidy, `tools/break_monitor.py`)
- Reads the Windows idle timer (`GetLastInputInfo`) for time since the last keypress or mouse move.
- After 15 minutes of work it sends an alert to the device. It clears the alert after 3 minutes away.
- The device side is a serial command (`a TEXT`, `k`) or an HTTP endpoint (`/alert`, `/clearAlert`).
- **For MIMO:** a PC script sends "Take a break" over USB, and MIMO says it aloud.

### A4. Hardware self-test over USB, with PASS/FAIL (Reed `tools/verify_board.py`)
- The script sends commands and checks the replies: `status`, then a display self-test, then a
  timed countdown. It checks that all 256 steps arrive in order and that the timing is accurate.
- **For MIMO:** the same approach works for the mic, speaker, buttons, display and battery,
  driven by serial commands. This is useful when the hardware arrives.

### A5. Command queue between the web task and the main loop (Reed, spidy)
- HTTP handlers never touch the display. They write one command into a shared slot inside
  `portENTER_CRITICAL(&cmdMux)`, and `loop()` applies it on its next pass.
- A serial console runs in parallel (`handleSerialConsole()`).
- **For MIMO:** use this for `/cmd` on the setup server and for serial test commands, so the audio
  and display code stays in one place.

### A6. Wi-Fi set over USB, not over the air (spidy, `w SSID|PASS`)
- spidy's README says a Wi-Fi password typed into its phone page travels unencrypted over the open
  AP, so it recommends setting it over the USB cable.
- **For MIMO:** keep the setup form, and also accept `w SSID|PASS` on serial as a safer option.

### A7. Captive portal and reset-reason logging (Reed, spidy)
- Reed runs a DNS server that answers every name with the device's IP, so phones open the setup
  page by themselves (`dnsServer.start(53, "*", ...)`). Our setup needs the user to type
  `192.168.4.1`, so this would help.
- Reed and spidy log `esp_reset_reason()` at boot. `BROWNOUT` shows when the power supply is too
  weak. That matters for a battery build.

### A8. Save battery: Wi-Fi only to set the clock (Nico-Mobile `syncTimeNTP()`)
- The device joins Wi-Fi, syncs time over NTP, then calls `WiFi.disconnect(true)` and
  `WiFi.mode(WIFI_OFF)`.
- Reed and spidy also lower the transmit power (`WiFi.setTxPower(WIFI_POWER_8_5dBm)`) to keep
  small PCB antennas stable.
- **For MIMO:** join Wi-Fi only for a request, then power the radio down, to extend battery life.

### A9. Eye styles and the spring feel (Nico-DeskBuddy, goofy, Neo, spidy)
- DeskBuddy `struct Eye`: eye size and pupil position follow targets through a spring-damper, so
  moods ease in and out.
- Neo `faceDraw()`: random double blinks, random glances to the side, and eyes that grow or shrink
  depending on which way they look.
- goofy `eyes.cpp`: 14 looks. Googly, cat (slit pupils), robot, heart, sleepy, sparkle and pixel
  styles, plus "happy" arcs when petted. Its anti-aliased shape code (`fillShape()`) is written for
  colour, so it would need a mono version.
- spidy `eyes`: four mono styles on a 32x8 grid (classic, round, outline, robot). They translate
  directly to MIMO's 128x64 OLED.
- **For MIMO:** a 128x64 eye engine with spring motion, double blinks and glances. Map MIMO's
  emotions to the styles, and make the hold-both-volume-buttons gesture show "happy".

### A10. Mini games on the OLED (Nico-DeskBuddy dino, Nico-Mobile tic-tac-toe / 2048 / minesweeper)
- DeskBuddy's dino game (`dinoUpdate()`, `drawDino()`) uses a touch sensor to jump. The volume
  buttons could do the same.
- Nico-Mobile has tic-tac-toe with a simple AI (`tttAIMove()`), plus 2048 and minesweeper. These
  are plain C++ logic, so they port easily.

### A11. Offline voice clips stored in their own flash partition (goofy `partitions_photos.csv`, Neo `ffat`)
- goofy and Neo put user data in a separate SPIFFS/FAT partition (about 5.9 MB in goofy's case),
  and leave a small app partition.
- **For MIMO:** this solves the 2 MB app partition problem for offline clips. Move the clips to a
  LittleFS partition and keep the firmware small. `offline_clips.h` is currently compiled in.

### A12. Upload pictures or clips from a web page (goofy `photos.cpp`, Nico-Mobile `img2epd.py`)
- The browser crops and resizes each picture, then uploads raw pixels. The device checks the size,
  writes the file to flash and shows the new image at once (`handleUploadData()`).
- Nico-Mobile's `img2epd.py` converts images to 1-bit bitmaps with dithering on the PC.
- **For MIMO:** upload offline audio clips (WAV) and mono face images (1-bit bitmaps) from the
  setup page, without rebuilding the firmware.

### A13. Non-blocking audio and sensing (lesson from Wolverine-Claws)
- Its README admits a blocking buzzer loop (`delay()` inside `makeBuzzerSweep()`) stops the sensor
  from being read, so a fast second shake is missed.
- **For MIMO:** keep the playback and recording tasks separate, and don't block the button check.
  The current `talkOnce()` and `speakerPlay()` block the loop during playback, so make them a task
  with a queue.

### A14. Serial events to a PC visualizer (Wolverine-Claws)
- The device sends a line such as `SHOOT`, and a Processing sketch on the PC draws the effect.
- **For MIMO:** send emotion and state lines over serial (`EMOTION happy`, `STATE listening`), and a
  PC sketch can show MIMO's face and state while you debug. This doesn't need MIMO's hardware.

---

## B. Needs an extra part

### B1. Tilt, shake and step tracking (Neo all-in-one, Wolverine-Claws)
- Parts: an IMU (QMI8658 as in Neo, or MPU-6050 as in Wolverine), about ₹150–₹250.
- Neo's `imuInit()` and `imuReadAll()` read the QMI8658 over I2C (addresses 0x6B and 0x6A).
- Step counter (`stepsOnSample()`): band-pass filter, threshold, count only after 3 steps in a row,
  and save to flash so the count survives a power cut.
- Shake detection (Wolverine `loop()`): a sudden change in the total acceleration triggers an event.
  Its README suggests gating it with a touch sensor so random shakes don't fire.
- **For MIMO:** eyes that follow the tilt, a flip-to-start timer, and a step counter if MIMO is worn.

### B2. Person presence with a camera (NEO-CAMERA-BOT)
- Motion detection without a neural network: a 16x12 grid of brightness values, compared with a
  slowly updated background, with the overall brightness shift removed (`analyze()`).
- Then a person check: a TensorFlow Lite Micro model (96x96 grayscale) on the S3's PSRAM
  (`personInit()`, `personScore()`).
- Telegram photo alerts, with a cooldown and a retry.
- **For MIMO:** MIMO could greet someone who comes into view. This needs a camera, and the DFRobot
  board in that repo is an ESP32-S3 with a camera and 8 MB PSRAM, so it would be a body swap rather
  than an add-on.
- **Privacy:** a camera in a room needs an on/off switch and a visible indicator. Keep the photos
  on the device unless the user chooses to send them.

### B3. E-paper screen for idle display (Nico-Mobile)
- A 2.7" SSD1680 e-paper keeps an image without power. Its driver notes in `GUIDE.md` give the exact
  init sequence. Full refresh takes about 1.8 s, and partial refresh uses a copy of the old frame.
- Apps: clock, quotes, a habit tracker with a monthly calendar and streaks, a book reader (page by
  page from LittleFS), and a stopwatch.
- **For MIMO:** a second display for the idle clock and a daily quote, drawn only once per minute to
  save battery.

### B4. Soil sensor, pump and plant watering (Nuke)
- Soil moisture from an analog sensor, a relay for the pump, thresholds, a cooldown, a maximum run
  time, a manual button and a watering history calendar in the web page.
- Sensor fault detection (`readMoisturePercent()`): a reading at the rail limits, or unstable
  readings, counts as "disconnected" after repeated evidence (hysteresis).
- Safety: the pump runs from its own supply, never from the ESP32 pins.
- **For MIMO:** "MIMO waters the plant" as an optional module. It needs a sensor, relay, pump and
  power supply, and the code is reusable.

---

## C. Later phases (online services)

### C1. Spotify voice control and now-playing (goofy)
- `tools/spotify_login.py` runs the OAuth login on the PC (a local callback server on port 8888,
  state check, token exchange), and writes the refresh token to `secrets.h`.
- The device refreshes the access token from the refresh token (`refreshAccessToken()`), reads
  now-playing with a JSON filter (`pollSpotify()`), and sends play, pause, next and previous.
- **For MIMO:** map the Whisper transcript to an intent ("play", "pause", "next"), then call the
  Spotify API. The OLED shows title, artist and a progress bar. Control needs Spotify Premium.

### C2. Live cricket scores with event animations (spidy)
- Fetches ESPN's public cricket scoreboard over plain HTTP with no key, follows the first live
  international match, and derives four, six and wicket events from the score jumps.
- Page rotation and the animations (FOUR, SIX, OUT, the WIN wave) are in the firmware.
- **For MIMO:** "MIMO, what's the score?" fetches it and speaks it. The API is unofficial, so it
  can break without notice, and the code already handles that with fallbacks.

### C3. Telegram remote status (Claude-usage-monitor, NEO-CAMERA-BOT)
- A bot sends status and alerts. The NEO camera has a raw TLS socket client for uploading photos
  (`tgSendPhoto()`).
- **Warning:** their tokens are compiled into the binary, which the Claude README admits. For MIMO,
  keep tokens in NVS, set during setup.

---

## Lessons to avoid (seen across the repos)
1. **Credentials in the firmware.** Wi-Fi passwords, OAuth tokens and bot tokens are hard-coded in
   several repos, and the Claude README says the binary can be read. Use NVS and the setup portal.
2. **Tokens in plain text on flash.** Claude-usage-monitor writes the OAuth token to
   `/config.json` in LittleFS.
3. **No login on web pages.** Every repo's web page, and the device commands behind it, accept
   requests from anyone on the same network. Our setup page and any command endpoint need a
   per-device secret.
4. **Certificates not checked.** goofy, NEO-CAMERA-BOT, Claude and our own `cloud.h` all use
   `setInsecure()`. Pin the certificates before release.
5. **Leftover settings override new firmware.** Claude's README: a saved config in flash can override
   compile-time settings, so erase flash when changing settings. Our `secrets.h` defaults have the
   same risk, since NVS wins once settings are saved.
6. **Blocking loops.** Wolverine's buzzer loop blocks sensing (see A13).
7. **RAM-only state.** DeskBuddy loses its alarms and reminders on reboot.
8. **Partition sizes.** Reed needs a 1.9 MB app partition, Neo a 16 MB flash layout, goofy a
   custom photo partition. Choose the partition before flashing, because changing it erases the flash.
9. **Missing files.** DeskBuddy's `platformio.ini` refers to `nano_main.cpp`, `c3_suspicious.cpp` and
   `c3_bug.cpp`, none of which are in the repo. Nuke refers to `test_oled_soil.cpp`, also missing.
10. **Hard-coded paths.** `download_portraits.py` writes to `d:/epaper/...`.
11. **Brownout.** Reed's README: a weak USB supply makes the board reset under Wi-Fi and LED load.
    A battery build needs a proper charger and regulator.

---

## Suggested order for MIMO
1. **Testing and setup (no new parts):** serial command channel and PASS/FAIL checker (A4, A5),
   captive portal and reset logging (A7), and the setup portal's `w SSID|PASS` command (A6).
2. **Battery:** Wi-Fi off between requests (A8), and offline clips moved to LittleFS (A11).
3. **Features:** quota dashboard and Telegram alert (A1), reminders and timer, spoken (A2, A3),
   and the eye engine (A9).
4. **Upload tool:** images and clips from the setup page (A12).
5. **Hardware options:** IMU (B1), e-paper (B3), camera (B2), plant module (B4).
6. **Online:** Spotify (C1), cricket scores (C2), Telegram status (C3).

Questions for you:
- Do you want to start with the testing and setup items (step 1), or with the quota dashboard?
- Should MIMO get an IMU, an e-paper screen or a camera later?
