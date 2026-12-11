// MIMO Phase 3 firmware (ESP32-S3).
//
// Controls:
//   volume up / down          change the volume (saved to flash)
//   both held together        talk (release to send)
//   both held at boot 5 s     setup portal
// Serial console (115200) and web (/cmd) take the same commands; type "help":
//   a TEXT | k                break alert until cleared (the PC break monitor uses these)
//   focus [N|stop]            focus timer, spoken when done
//   remind HH:MM TEXT | reminders | del N   reminders, spoken when they fire
//   alarm HH:MM | alarm off   alarm with a tone
//   vol N | mood NAME | eyes N | play NAME | status
// Serial events (lines starting with "EV ") feed tools/serial_visualizer.py.
//
// Work runs in two background tasks (jobs.h), so nothing here waits for sound or the network.
// NOT TESTED ON HARDWARE YET.

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <LittleFS.h>
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <time.h>
#include "config.h"
#include "logic.h"
#include "store.h"
#include "provisioning.h"
#include "jobs.h"
#include "eyes.h"
#include "web.h"
#include "ota.h"

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);
Store store;
Settings settings;

// ---------------- state shown on the screen ----------------
static char gState[16] = "idle";
static Mood gMood = MOOD_NEUTRAL;
static uint32_t gMoodUntil = 0;          // 0 = until changed
static char gFooter[24] = "";
static char gOverlayTitle[24] = "";
static char gOverlayBody[120] = "";
static uint32_t gOverlayUntil = 0;       // 0 = no overlay
static bool gAlert = false;
static char gAlertText[80] = "";
static uint32_t gTimerEndMs = 0;         // "timer N" (0 = none)
static bool gFocusActive = false;
static uint32_t gFocusEndMs = 0;
static bool gTalking = false;
static EyeAnim gEye;

// ---------------- helpers ----------------
static void emit(const char* key, const char* value) { Serial.printf("EV %s %s\n", key, value); }

static void setState(const char* s) {
  if (strcmp(gState, s) == 0) return;
  strlcpy(gState, s, sizeof(gState));
  emit("STATE", gState);
  if (!strcmp(s, "thinking")) {
    gMood = MOOD_THINKING;
    gMoodUntil = 0;
  } else if (!strcmp(s, "idle") && gMoodUntil == 0) {
    gMood = MOOD_NEUTRAL;
  }
}

static void setMood(Mood m, uint32_t untilMs) {
  gMood = m;
  gMoodUntil = untilMs;
  emit("MOOD", moodName(m));
}

static Mood currentMood(uint32_t now) {
  if (gMoodUntil != 0 && (int32_t)(now - gMoodUntil) >= 0) {
    gMood = MOOD_NEUTRAL;
    gMoodUntil = 0;
  }
  return gMood;
}

static void showOverlay(const char* title, const char* body, uint32_t ms, uint32_t now) {
  strlcpy(gOverlayTitle, title, sizeof(gOverlayTitle));
  strlcpy(gOverlayBody, body, sizeof(gOverlayBody));
  gOverlayUntil = now + ms;
}

static void setFooter(const char* s) { strlcpy(gFooter, s, sizeof(gFooter)); }

static bool clockNow(struct tm& t) { return getLocalTime(&t, 0); }

static void clockText(char* out, size_t n) {
  struct tm t;
  if (clockNow(t)) snprintf(out, n, "%02d:%02d", t.tm_hour, t.tm_min);
  else strlcpy(out, "--:--", n);
}

// ---------------- commands (serial and web) ----------------
static String helpText() {
  return "a TEXT | k | timer SECONDS | focus [N|stop] | remind HH:MM TEXT | reminders | del N | "
         "alarm HH:MM|off | vol N | mood NAME | eyes 0-2 | play NAME | listen on|off | status";
}

String mimoStatusJson() {
  char clock[8];
  clockText(clock, sizeof(clock));
  uint32_t now = millis();
  uint32_t focusLeft = gFocusActive ? remainingMs(gFocusEndMs, now) / 1000 : 0;
  String j = "{";
  j += "\"fw\":\"" FW_VERSION "\",";
  j += "\"state\":\"" + String(gState) + "\",";
  j += "\"mood\":\"" + String(moodName(currentMood(now))) + "\",";
  j += "\"volume\":" + String(store.volume) + ",";
  j += "\"clock\":\"" + String(clock) + "\",";
  j += "\"online\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  j += "\"focusSecondsLeft\":" + String(focusLeft) + ",";
  j += "\"alert\":" + String(gAlert ? "true" : "false") + ",";
  j += "\"alarm\":" + String(store.alarm.active ? "true" : "false");
  j += "}";
  return j;
}

String mimoRunLine(const char* line) {
  Command c;
  if (!parseCommand(line, c) || c.type == C_NONE) return "";
  uint32_t now = millis();
  switch (c.type) {
    case C_HELP:
      return helpText();

    case C_STATUS:
      return mimoStatusJson();

    case C_ALERT:
      gAlert = true;
      strlcpy(gAlertText, c.text, sizeof(gAlertText));
      emit("ALERT", c.text);
      audioPost(audioTone(TONE_CHIME, 700));
      netSpeak("It is time to take a break.");
      return "alert on";

    case C_CLEAR_ALERT:
      gAlert = false;
      emit("ALERT", "clear");
      return "alert cleared";

    case C_FOCUS_START:
      gFocusActive = true;
      gFocusEndMs = now + (uint32_t)c.num * 60000UL;
      emit("FOCUS", "start");
      return "focus started, " + String(c.num) + " min";

    case C_FOCUS_STOP:
      gFocusActive = false;
      emit("FOCUS", "stop");
      return "focus stopped";

    case C_REMIND_ADD: {
      int slot = storeFreeReminder(store);
      if (slot < 0) return "reminders full (5)";
      Reminder& r = store.reminders[slot];
      r.minute = (uint16_t)c.minute;
      r.active = 1;
      r.lastDay = -1;
      strlcpy(r.text, c.text, sizeof(r.text));
      storeSaveReminders(store);
      return "reminder " + String(slot + 1) + " saved";
    }

    case C_REMIND_LIST: {
      String out;
      char hhmm[8];
      for (int i = 0; i < MAX_REMINDERS; i++) {
        if (!store.reminders[i].active) continue;
        formatHHMM(store.reminders[i].minute, hhmm, sizeof(hhmm));
        out += String(i + 1) + ". " + hhmm + " " + store.reminders[i].text + "\n";
      }
      return out.length() ? out : "no reminders";
    }

    case C_REMIND_DEL:
      if (!store.reminders[c.num - 1].active) return "no reminder " + String(c.num);
      store.reminders[c.num - 1].active = 0;
      storeSaveReminders(store);
      return "reminder " + String(c.num) + " removed";

    case C_ALARM_SET:
      store.alarm.minute = (uint16_t)c.minute;
      store.alarm.active = 1;
      store.alarm.lastDay = -1;
      storeSaveAlarm(store);
      return "alarm set";

    case C_ALARM_OFF:
      store.alarm.active = 0;
      storeSaveAlarm(store);
      return "alarm off";

    case C_VOLUME:
      store.volume = c.num > VOLUME_MAX ? VOLUME_MAX : c.num;
      gVolume = store.volume;
      storeSaveInt("vol", store.volume);
      showOverlay("Volume", "", 1500, now);
      return "volume " + String(store.volume);

    case C_MOOD:
      setMood(moodFromName(c.text), now + 10000);
      return "mood " + String(c.text);

    case C_EYES:
      store.eyeStyle = c.num;
      storeSaveInt("eyes", store.eyeStyle);
      return "eyes style " + String(c.num);

    case C_TIMER:
      gTimerEndMs = now + (uint32_t)c.num * 1000UL;
      emit("TIMER", ("start " + String(c.num) + " s").c_str());
      return "timer " + String(c.num) + " s started";

    case C_LISTEN:
      gListenOn = c.num == 1;
      emit("LISTEN", gListenOn ? "on" : "off");
      return gListenOn ? "listening for MIMO" : "listening off";

    case C_PLAY:
      audioPost(audioClip(c.text));
      return "playing " + String(c.text);

    default:
      return "unknown command, type help";
  }
}

// ---------------- scheduled events ----------------
static void schedule(uint32_t now) {
  struct tm t;
  if (!clockNow(t)) return;
  int minuteOfDay = t.tm_hour * 60 + t.tm_min;
  int day = t.tm_year * 400 + t.tm_yday;

  for (int i = 0; i < MAX_REMINDERS; i++) {
    Reminder& r = store.reminders[i];
    if (slotDue(r.active, r.minute, r.lastDay, minuteOfDay, day)) {
      emit("REMINDER", r.text);
      showOverlay("REMINDER", r.text, REMINDER_SHOW_MS, now);
      netSpeak(r.text);
    }
  }

  if (slotDue(store.alarm.active, store.alarm.minute, store.alarm.lastDay, minuteOfDay, day)) {
    emit("ALARM", "ring");
    showOverlay("ALARM", "Wake up", ALARM_DURATION_MS, now);
    audioPost(audioTone(TONE_ALARM, ALARM_DURATION_MS));
  }

  if (gTimerEndMs != 0 && remainingMs(gTimerEndMs, now) == 0) {
    gTimerEndMs = 0;
    emit("TIMER", "done");
    showOverlay("TIMER", "Time is up!", 10000, now);
    audioPost(audioTone(TONE_CHIME, 900));
    netSpeak("Your timer is finished.");
  }

  if (gFocusActive && remainingMs(gFocusEndMs, now) == 0) {
    gFocusActive = false;
    emit("FOCUS", "done");
    showOverlay("FOCUS DONE", "Time for a break", 10000, now);
    audioPost(audioTone(TONE_CHIME, 900));
    netSpeak("Focus session finished. Time for a break.");
  }
}

// ---------------- messages from the background tasks ----------------
static void drainUi(uint32_t now) {
  UiMsg m;
  while (gUiQ && xQueueReceive(gUiQ, &m, 0) == pdTRUE) {
    switch (m.kind) {
      case UI_STATE: setState(m.text); break;
      case UI_STATUS:
        setFooter(m.text);
        emit("STATUS", m.text);
        break;
      case UI_MOOD: setMood(moodFromName(m.text), now + 6000); break;
      case UI_HEARD:
        emit("HEARD", m.text);
        showOverlay("You said", m.text, 6000, now);
        break;
      case UI_REPLY:
        emit("REPLY", m.text);
        showOverlay("MIMO", m.text, 9000, now);
        break;
      case UI_COMMAND: {
        // The model asked for a command. Only the allowed ones run.
        if (!isAllowedReplyCommand(m.text)) {
          emit("COMMAND", ("ignored " + String(m.text)).c_str());
          break;
        }
        String result = mimoRunLine(m.text);
        emit("COMMAND", (String(m.text) + " -> " + result).c_str());
        break;
      }
      case UI_DEBUG:
        Serial.printf("EV DEBUG %s\n", m.text);
        break;
      case UI_WAKE:
        emit("WAKE", "heard");
        showOverlay("MIMO", "Yes?", 3000, now);
        break;
    }
  }
}

// ---------------- buttons (never blocking) ----------------
static void buttonsPoll(uint32_t now) {
  static bool prevUp = false, prevDn = false, combo = false;
  static uint32_t bothSince = 0;
  static bool upRaw = false, dnRaw = false, upStable = false, dnStable = false;
  static uint32_t upChanged = 0, dnChanged = 0;

  bool up = digitalRead(PIN_VOL_UP) == LOW;
  bool dn = digitalRead(PIN_VOL_DOWN) == LOW;
  if (up != upRaw) { upRaw = up; upChanged = now; }
  if (dn != dnRaw) { dnRaw = dn; dnChanged = now; }
  if (now - upChanged >= 25) upStable = upRaw;   // debounce: stable for 25 ms
  if (now - dnChanged >= 25) dnStable = dnRaw;
  up = upStable;
  dn = dnStable;

  bool both = up && dn;
  if (both) {
    if (bothSince == 0) bothSince = now;
    combo = true;
    if (!gTalking && now - bothSince >= 150) {
      gTalking = true;
      AudioCmd c = {};
      c.kind = A_CAP_TALK;
      audioPost(c);
    }
  } else {
    bothSince = 0;
    if (gTalking) {
      gTalking = false;
      AudioCmd c = {};
      c.kind = A_CAP_STOP;
      audioPost(c);
    }
  }

  // A single button released without a combo: change the volume by one step.
  if (!both && prevUp && !up && !combo) {
    store.volume = stepVolume(store.volume, +1);
    gVolume = store.volume;
    storeSaveInt("vol", store.volume);
    char b[8];
    snprintf(b, sizeof(b), "%d", store.volume);
    showOverlay("Volume", b, 1500, now);
    emit("VOLUME", b);
  }
  if (!both && prevDn && !dn && !combo) {
    store.volume = stepVolume(store.volume, -1);
    gVolume = store.volume;
    storeSaveInt("vol", store.volume);
    char b[8];
    snprintf(b, sizeof(b), "%d", store.volume);
    showOverlay("Volume", b, 1500, now);
    emit("VOLUME", b);
  }
  if (!up && !dn) combo = false;
  prevUp = up;
  prevDn = dn;
}

// ---------------- serial console ----------------
static char gLine[160];
static size_t gLineLen = 0;

static void serialPoll() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (gLineLen) {
        gLine[gLineLen] = '\0';
        String reply = mimoRunLine(gLine);
        if (reply.length()) Serial.println("> " + reply);
        gLineLen = 0;
      }
    } else if (gLineLen < sizeof(gLine) - 1) {
      gLine[gLineLen++] = c;
    }
  }
}

// ---------------- drawing ----------------
static void drawFrame(uint32_t now) {
  display.clearDisplay();
  if (gAlert) {
    drawAlert(gAlertText, ((now / ALERT_FLASH_PERIOD_MS) & 1) == 0);
  } else if (gOverlayUntil != 0 && (int32_t)(now - gOverlayUntil) < 0) {
    drawOverlay(gOverlayTitle, gOverlayBody);
  } else {
    gOverlayUntil = 0;
    float open = 1, lx = 0, ly = 0;
    eyeAnimTick(gEye, now, currentMood(now), open, lx, ly);
    drawEyes(open, lx, ly, store.eyeStyle);
    char footer[24];
    if (gFocusActive) {
      uint32_t s = remainingMs(gFocusEndMs, now) / 1000;
      snprintf(footer, sizeof(footer), "Focus %02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
    } else if (gFooter[0]) {
      strlcpy(footer, gFooter, sizeof(footer));
    } else {
      clockText(footer, sizeof(footer));
    }
    drawFooter(footer);
  }
  display.display();
}

// ---------------- boot ----------------
static bool bothHeldAtBoot() {
  return digitalRead(PIN_VOL_UP) == LOW && digitalRead(PIN_VOL_DOWN) == LOW;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("MIMO %s\n", FW_VERSION);

  pinMode(PIN_VOL_UP, INPUT_PULLUP);
  pinMode(PIN_VOL_DOWN, INPUT_PULLUP);
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) Serial.println("EV ERROR display not found");

  storeLoad(store);
  storeEnsureToken(store);
  gVolume = store.volume;
  Serial.printf("device token (for web routes): %s\n", store.deviceToken);

  if (!LittleFS.begin(false, "/littlefs", 5, "spiffs")) {
    Serial.println("EV ERROR storage not mounted (no clips)");
  } else {
    LittleFS.mkdir("/clips");
  }

  eyeAnimInit(gEye, millis(), (uint32_t)esp_random());

  bool forceSetup = false;
  if (bothHeldAtBoot()) {
    uint32_t t = millis();
    while (bothHeldAtBoot() && millis() - t < SETUP_HOLD_MS) delay(10);
    forceSetup = millis() - t >= SETUP_HOLD_MS;
  }
  settings = loadSettings();
  if (forceSetup || !settings.complete()) {
    showOverlay("SETUP", "Join MIMO-Setup", 600000, millis());
    emit("STATE", "setup");
    runSetupPortal();    // never returns; restarts after saving
  }

  micBegin();
  speakerBegin();
  jobsStart();

  bool online = connectWifi(settings);
  if (online) {
    otaMarkRunningImageValid();
    configTzTime(TZ_STRING, NTP_SERVER);
    if (otaCheckAndUpdate()) {
      setFooter("Updating...");
      ESP.restart();
    }
  } else {
    setFooter("Offline mode");
  }

  webRoutes();
  setState("idle");
  Serial.printf("MIMO %s ready. online=%d volume=%d\n", FW_VERSION, online, store.volume);
}

void loop() {
  uint32_t now = millis();
  buttonsPoll(now);
  serialPoll();
  server.handleClient();

  static uint32_t lastSchedule = 0;
  if (now - lastSchedule >= 500) {
    lastSchedule = now;
    schedule(now);
  }

  drainUi(now);

  static uint32_t lastFrame = 0;
  if (now - lastFrame >= EYES_FRAME_MS) {
    lastFrame = now;
    drawFrame(now);
  }
  vTaskDelay(1);
}
