#pragma once
// Pure logic with no hardware calls, so it can be tested on the PC (see tests/).

#include <ArduinoJson.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"

// ---------------- LLM reply ----------------
struct Reply {
  String text;
  String emotion;
  String command;   // optional device command from the model, checked before it runs
};

inline bool isValidEmotion(const String& e) {
  return e == "neutral" || e == "happy" || e == "sad" || e == "surprised" ||
         e == "thinking" || e == "sleepy";
}

// Parses {"reply": "...", "emotion": "..."}. Unknown emotions become "neutral".
inline bool parseReplyJson(const String& content, Reply& out) {
  JsonDocument doc;
  if (deserializeJson(doc, content)) return false;
  out.text = doc["reply"].as<String>();
  String e = doc["emotion"].as<String>();
  out.emotion = isValidEmotion(e) ? e : String("neutral");
  out.command = doc["command"] | "";
  return out.text.length() > 0;
}

// Only these reply commands may run on the device.
inline bool isAllowedReplyCommand(const char* c) {
  return !strncmp(c, "timer ", 6) || !strncmp(c, "focus ", 6) || !strncmp(c, "remind ", 7) ||
         !strncmp(c, "alarm ", 6) || !strncmp(c, "mood ", 5);
}

// ---------------- voice activity and wake word ----------------
inline uint32_t rms16(const int16_t* s, size_t n) {
  if (n == 0) return 0;
  uint64_t acc = 0;
  for (size_t i = 0; i < n; i++) {
    int32_t v = s[i];
    acc += (uint64_t)(v * v);
  }
  return (uint32_t)sqrt((double)acc / (double)n);
}

inline uint32_t peak16(const int16_t* s, size_t n) {
  uint32_t p = 0;
  for (size_t i = 0; i < n; i++) {
    int32_t v = s[i] < 0 ? -(int32_t)s[i] : s[i];
    if ((uint32_t)v > p) p = (uint32_t)v;
  }
  return p;
}

struct Vad {
  bool inSpeech = false;
  uint32_t speechMs = 0;
  uint32_t silenceMs = 0;
};

enum VadEvent { VAD_NONE, VAD_START, VAD_END };

// Speech starts after VAD_START_MS of loud sound, and ends after VAD_END_MS of quiet.
inline VadEvent vadFeed(Vad& v, uint32_t rms, uint32_t chunkMs) {
  if (!v.inSpeech) {
    if (rms >= VAD_SPEECH_RMS) {
      v.speechMs += chunkMs;
      if (v.speechMs >= VAD_START_MS) {
        v.inSpeech = true;
        v.silenceMs = 0;
        return VAD_START;
      }
    } else {
      v.speechMs = 0;
    }
    return VAD_NONE;
  }
  if (rms < VAD_SILENCE_RMS) {
    v.silenceMs += chunkMs;
    if (v.silenceMs >= VAD_END_MS) {
      v.inSpeech = false;
      v.speechMs = 0;
      return VAD_END;
    }
  } else {
    v.silenceMs = 0;
  }
  return VAD_NONE;
}

inline bool isWordChar(char c) { return isalnum((unsigned char)c) != 0; }

// Looks for the wake word ("MIMO" and how it is often heard) as a whole word.
// rest gets the text after it, without leading punctuation. Returns true if it was found.
inline bool wakeMatch(const char* text, char* rest, size_t restLen) {
  static const char* WORDS[] = {"mimo", "mymo", "mimmo", "meemo", "mimoh", "meemaw", "mimoo", "mino", "mimu"};
  rest[0] = '\0';
  size_t n = strlen(text);
  char low[256];
  size_t m = n < sizeof(low) - 1 ? n : sizeof(low) - 1;
  for (size_t i = 0; i < m; i++) low[i] = (char)tolower((unsigned char)text[i]);
  low[m] = '\0';
  for (const char* w : WORDS) {
    size_t wl = strlen(w);
    for (size_t p = 0; p + wl <= m; p++) {
      if (strncmp(low + p, w, wl) != 0) continue;
      bool before = p == 0 || !isWordChar(low[p - 1]);
      bool after = p + wl >= m || !isWordChar(low[p + wl]);
      if (!before || !after) continue;
      size_t k = p + wl;
      while (k < n && !isWordChar(text[k])) k++;   // skip punctuation and spaces
      size_t len = n - k;
      if (len >= restLen) len = restLen - 1;
      memcpy(rest, text + k, len);
      rest[len] = '\0';
      return true;
    }
  }
  return false;
}

// ---------------- audio ----------------
// Writes a 44-byte WAV header for 16-bit mono PCM with `dataBytes` of audio.
inline void writeWavHeader(uint8_t* h, uint32_t dataBytes, uint32_t rate) {
  auto put32 = [&](int off, uint32_t v) { memcpy(h + off, &v, 4); };
  auto put16 = [&](int off, uint16_t v) { memcpy(h + off, &v, 2); };
  memcpy(h, "RIFF", 4);
  put32(4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(16, 16);
  put16(20, 1);
  put16(22, 1);
  put32(24, rate);
  put32(28, rate * 2);
  put16(32, 2);
  put16(34, 16);
  memcpy(h + 36, "data", 4);
  put32(40, dataBytes);
}

inline float volumeGain(int volume) {
  if (volume < 0) volume = 0;
  if (volume > VOLUME_MAX) volume = VOLUME_MAX;
  return volume / (float)VOLUME_MAX;
}

inline int stepVolume(int volume, int delta) {
  int v = volume + delta;
  if (v < 0) return 0;
  if (v > VOLUME_MAX) return VOLUME_MAX;
  return v;
}

inline int16_t scaleSample(int16_t s, float gain) {
  float x = s * gain;
  if (x > 32767.0f) x = 32767.0f;
  if (x < -32768.0f) x = -32768.0f;
  return (int16_t)x;
}

// 24-bit sample left-justified in a 32-bit I2S slot -> 16-bit.
inline int16_t micSampleTo16(int32_t raw) { return (int16_t)(raw >> 16); }

// Tone sample for a sine at `freq` Hz, sample index `n`, at rate `rate`, amplitude `amp`.
inline int16_t toneSample(uint32_t n, uint32_t freq, uint32_t rate, int16_t amp) {
  float t = (float)n / (float)rate;
  return (int16_t)(amp * sinf(2.0f * 3.14159265f * freq * t));
}

// ---------------- moods ----------------
enum Mood { MOOD_NEUTRAL, MOOD_HAPPY, MOOD_SAD, MOOD_SURPRISED, MOOD_THINKING, MOOD_SLEEPY, MOOD_COUNT };

inline Mood moodFromName(const char* n) {
  if (!strcmp(n, "happy")) return MOOD_HAPPY;
  if (!strcmp(n, "sad")) return MOOD_SAD;
  if (!strcmp(n, "surprised")) return MOOD_SURPRISED;
  if (!strcmp(n, "thinking")) return MOOD_THINKING;
  if (!strcmp(n, "sleepy")) return MOOD_SLEEPY;
  return MOOD_NEUTRAL;
}

inline const char* moodName(Mood m) {
  static const char* names[MOOD_COUNT] = {"neutral", "happy", "sad", "surprised", "thinking", "sleepy"};
  return (m >= 0 && m < MOOD_COUNT) ? names[m] : "neutral";
}

// ---------------- time of day ----------------
// "7:05", "07:05", "19:30" -> minute of day. False if not a valid time.
inline bool parseHHMM(const char* s, int& minuteOfDay) {
  int h = 0, m = 0, digits = 0;
  const char* p = s;
  while (*p && isdigit((unsigned char)*p) && digits < 2) { h = h * 10 + (*p - '0'); p++; digits++; }
  if (digits == 0 || *p != ':') return false;
  p++;
  digits = 0;
  while (*p && isdigit((unsigned char)*p) && digits < 2) { m = m * 10 + (*p - '0'); p++; digits++; }
  if (digits != 2 || (*p && *p != ' ')) return false;
  if (h > 23 || m > 59) return false;
  minuteOfDay = h * 60 + m;
  return true;
}

inline void formatHHMM(int minuteOfDay, char* out, size_t n) {
  snprintf(out, n, "%02d:%02d", (minuteOfDay / 60) % 24, minuteOfDay % 60);
}

// A reminder or alarm fires once per day, at its minute. lastDay remembers the day it last fired.
inline bool slotDue(bool active, uint16_t minute, int32_t& lastDay, int minuteOfDay, int dayNumber) {
  if (!active || minute != minuteOfDay || lastDay == dayNumber) return false;
  lastDay = dayNumber;
  return true;
}

#define MAX_REMINDERS 5
struct Reminder {
  uint16_t minute;
  uint8_t active;
  char text[40];
  int32_t lastDay;
};

struct Alarm {
  uint16_t minute;
  uint8_t active;
  int32_t lastDay;
};

// ---------------- focus timer ----------------
// Milliseconds left until endMs. Handles millis() wrap-around.
inline uint32_t remainingMs(uint32_t endMs, uint32_t nowMs) {
  int32_t d = (int32_t)(endMs - nowMs);
  return d > 0 ? (uint32_t)d : 0;
}

// ---------------- eye animation ----------------
struct Spring {
  float x;
  float v;
};

inline void springStep(Spring& s, float target, float k, float damping) {
  s.v = (s.v + (target - s.x) * k) * damping;
  s.x += s.v;
}

inline uint32_t lcgNext(uint32_t& s) {
  s = s * 1664525u + 1013904223u;
  return s;
}

inline uint32_t randRange(uint32_t& seed, uint32_t lo, uint32_t hi) {
  return lo + (hi > lo ? lcgNext(seed) % (hi - lo) : 0);
}

struct EyeAnim {
  Spring open, lookX, lookY;
  uint32_t nextBlink, blinkStart, nextGlance, glanceEnd;
  uint32_t seed;
  uint8_t blinking;
  float glanceX;
};

inline void eyeAnimInit(EyeAnim& a, uint32_t now, uint32_t seed) {
  memset(&a, 0, sizeof(a));
  a.seed = seed;
  a.open.x = 1.0f;
  a.nextBlink = now + randRange(a.seed, 2000, 5000);
  a.nextGlance = now + randRange(a.seed, 3000, 7000);
}

// One animation frame. Outputs: open 0..1.3, look -1..1.
// Blinks close and open. About one blink in four is followed by a quick second blink.
inline void eyeAnimTick(EyeAnim& a, uint32_t now, Mood mood, float& open, float& lookX, float& lookY) {
  float blinkK = 1.0f;
  if (!a.blinking && now >= a.nextBlink) {
    a.blinking = 1;
    a.blinkStart = now;
  }
  if (a.blinking) {
    uint32_t t = now - a.blinkStart;
    if (t < BLINK_MS) {
      float u = (float)t / (float)BLINK_MS;   // 0..1
      blinkK = fabsf(2.0f * u - 1.0f);        // open, closed at the middle, open
    } else {
      a.blinking = 0;
      blinkK = 1.0f;
      bool twice = randRange(a.seed, 0, 4) == 0;
      a.nextBlink = now + (twice ? 200u : randRange(a.seed, 2000, 6000));
    }
  }

  if (now >= a.nextGlance) {
    a.glanceX = (float)((int32_t)randRange(a.seed, 0, 201) - 100) / 100.0f;
    a.glanceEnd = now + 700;
    a.nextGlance = now + randRange(a.seed, 3000, 7000);
  }
  float glanceTarget = (now < a.glanceEnd) ? a.glanceX : 0.0f;

  float openTarget = 1.0f, lyTarget = 0.0f;
  switch (mood) {
    case MOOD_HAPPY: openTarget = 0.45f; break;
    case MOOD_SAD: openTarget = 0.75f; lyTarget = 0.35f; break;
    case MOOD_SURPRISED: openTarget = 1.25f; break;
    case MOOD_THINKING: lyTarget = -0.5f; break;
    case MOOD_SLEEPY: openTarget = 0.35f; break;
    default: break;
  }

  // The mood opening eases with a spring. The blink is applied directly, so it closes fully.
  springStep(a.open, openTarget, 0.35f, 0.6f);
  springStep(a.lookX, glanceTarget, 0.12f, 0.7f);
  springStep(a.lookY, lyTarget, 0.12f, 0.7f);

  float o = a.open.x * blinkK;
  open = o < 0 ? 0 : (o > 1.3f ? 1.3f : o);
  lookX = a.lookX.x < -1 ? -1 : (a.lookX.x > 1 ? 1 : a.lookX.x);
  lookY = a.lookY.x < -1 ? -1 : (a.lookY.x > 1 ? 1 : a.lookY.x);
  (void)lookY;
}

// Eye geometry on the 128x64 OLED.
struct Rect {
  int x, y, w, h, r;
};

enum EyeStyle { STYLE_CLASSIC = 0, STYLE_ROUND = 1, STYLE_ROBOT = 2, STYLE_COUNT = 3 };

// Body of the left (side = -1) or right (side = +1) eye.
inline Rect eyeBody(int side, float open, int style) {
  const int cx = 64 + side * 26;
  const int cy = 32;
  int w = (style == STYLE_ROBOT) ? 28 : 32;
  int hFull = (style == STYLE_ROUND) ? w : 36;
  int h = (int)lroundf(hFull * open);
  if (h < 2) h = 2;
  if (h > 46) h = 46;
  int r = (style == STYLE_ROUND) ? (h < w ? h : w) / 2 : (style == STYLE_ROBOT ? 2 : 9);
  return {cx - w / 2, cy - h / 2, w, h, r};
}

// Pupil inside the body, moved by the look direction. Robot eyes have no pupil.
inline bool pupilRect(const Rect& body, int style, float lookX, float lookY, Rect& out) {
  if (style == STYLE_ROBOT || body.h < 10) return false;
  int pw = body.w * 2 / 5;
  int ph = body.h * 2 / 5;
  int cx = body.x + body.w / 2 + (int)lroundf(lookX * (body.w * 0.22f));
  int cy = body.y + body.h / 2 + (int)lroundf(lookY * (body.h * 0.2f));
  int x = cx - pw / 2, y = cy - ph / 2;
  int minX = body.x + 2, maxX = body.x + body.w - pw - 2;
  int minY = body.y + 2, maxY = body.y + body.h - ph - 2;
  if (x < minX) x = minX;
  if (x > maxX) x = maxX;
  if (y < minY) y = minY;
  if (y > maxY) y = maxY;
  out = {x, y, pw, ph, 2};
  return true;
}

// ---------------- commands (serial and web share one parser) ----------------
enum CmdType {
  C_NONE, C_UNKNOWN, C_HELP, C_STATUS, C_ALERT, C_CLEAR_ALERT, C_FOCUS_START, C_FOCUS_STOP,
  C_REMIND_ADD, C_REMIND_LIST, C_REMIND_DEL, C_ALARM_SET, C_ALARM_OFF, C_VOLUME, C_MOOD,
  C_EYES, C_PLAY, C_TIMER, C_LISTEN
};

struct Command {
  CmdType type;
  int num;
  int minute;
  char text[80];
};

// Reads one word from s. Returns a pointer past the word and any spaces after it.
inline const char* nextWord(const char* s, char* word, size_t n) {
  while (*s == ' ') s++;
  size_t i = 0;
  while (*s && *s != ' ' && *s != '\r' && *s != '\n') {
    if (i < n - 1) word[i++] = (char)tolower((unsigned char)*s);
    s++;
  }
  word[i] = '\0';
  while (*s == ' ') s++;
  return s;
}

// Copies the rest of the line, without trailing spaces or line breaks.
inline void restOfLine(const char* s, char* out, size_t n) {
  size_t len = strlen(s);
  while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ')) len--;
  if (len >= n) len = n - 1;
  memcpy(out, s, len);
  out[len] = '\0';
}

// Commands:
//   a TEXT            show a break alert until cleared
//   k                 clear the alert
//   focus [N|stop]    start a focus timer of N minutes (default 15), or stop it
//   remind HH:MM TXT  add a reminder        reminders   list them        del N   remove one
//   alarm HH:MM|off   set or clear the alarm
//   vol N             volume 0..10          mood NAME   show a mood
//   eyes N            eye style 0..2        play NAME   play /clips/NAME.wav
//   status | help
inline bool parseCommand(const char* line, Command& c) {
  memset(&c, 0, sizeof(c));
  c.type = C_NONE;
  char w[16];
  const char* rest = nextWord(line, w, sizeof(w));
  if (w[0] == '\0') return false;

  if (!strcmp(w, "a")) {
    restOfLine(rest, c.text, sizeof(c.text));
    c.type = c.text[0] ? C_ALERT : C_UNKNOWN;
  } else if (!strcmp(w, "k")) {
    c.type = C_CLEAR_ALERT;
  } else if (!strcmp(w, "help") || !strcmp(w, "?")) {
    c.type = C_HELP;
  } else if (!strcmp(w, "status") || !strcmp(w, "s")) {
    c.type = C_STATUS;
  } else if (!strcmp(w, "focus")) {
    char arg[16];
    rest = nextWord(rest, arg, sizeof(arg));
    if (!strcmp(arg, "stop")) {
      c.type = C_FOCUS_STOP;
    } else {
      int n = arg[0] ? atoi(arg) : FOCUS_DEFAULT_MIN;
      if (n < 1 || n > 180) { c.type = C_UNKNOWN; }
      else { c.type = C_FOCUS_START; c.num = n; }
    }
  } else if (!strcmp(w, "remind")) {
    char t[16];
    rest = nextWord(rest, t, sizeof(t));
    int m = 0;
    if (parseHHMM(t, m) && rest[0]) {
      c.type = C_REMIND_ADD;
      c.minute = m;
      restOfLine(rest, c.text, sizeof(c.text));
    } else {
      c.type = C_UNKNOWN;
    }
  } else if (!strcmp(w, "reminders") || !strcmp(w, "r")) {
    c.type = C_REMIND_LIST;
  } else if (!strcmp(w, "del")) {
    char n[8];
    nextWord(rest, n, sizeof(n));
    c.num = atoi(n);
    c.type = (c.num >= 1 && c.num <= MAX_REMINDERS) ? C_REMIND_DEL : C_UNKNOWN;
  } else if (!strcmp(w, "alarm")) {
    char t[16];
    nextWord(rest, t, sizeof(t));
    if (!strcmp(t, "off")) { c.type = C_ALARM_OFF; }
    else if (parseHHMM(t, c.minute)) { c.type = C_ALARM_SET; }
    else { c.type = C_UNKNOWN; }
  } else if (!strcmp(w, "vol")) {
    char n[8];
    nextWord(rest, n, sizeof(n));
    if (n[0] >= '0' && n[0] <= '9') { c.type = C_VOLUME; c.num = atoi(n); }
    else { c.type = C_UNKNOWN; }
  } else if (!strcmp(w, "mood")) {
    restOfLine(rest, c.text, sizeof(c.text));
    c.type = c.text[0] ? C_MOOD : C_UNKNOWN;
  } else if (!strcmp(w, "eyes")) {
    char n[8];
    nextWord(rest, n, sizeof(n));
    c.num = atoi(n);
    c.type = (n[0] >= '0' && n[0] <= '9' && c.num < STYLE_COUNT) ? C_EYES : C_UNKNOWN;
  } else if (!strcmp(w, "timer")) {
    char n[10];
    nextWord(rest, n, sizeof(n));
    c.num = atoi(n);
    c.type = (n[0] >= '0' && n[0] <= '9' && c.num >= 1 && c.num <= 86400) ? C_TIMER : C_UNKNOWN;
  } else if (!strcmp(w, "listen")) {
    char n[8];
    nextWord(rest, n, sizeof(n));
    if (!strcmp(n, "on")) { c.type = C_LISTEN; c.num = 1; }
    else if (!strcmp(n, "off")) { c.type = C_LISTEN; c.num = 0; }
    else { c.type = C_UNKNOWN; }
  } else if (!strcmp(w, "play")) {
    nextWord(rest, c.text, sizeof(c.text));
    c.type = c.text[0] ? C_PLAY : C_UNKNOWN;
  } else {
    c.type = C_UNKNOWN;
  }
  return true;
}
