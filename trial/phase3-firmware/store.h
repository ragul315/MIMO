#pragma once
// Settings kept in flash (NVS). Reminders and the alarm are stored here, so they survive a reboot.

#include <Preferences.h>
#include <esp_system.h>
#include "config.h"
#include "logic.h"

struct Store {
  Reminder reminders[MAX_REMINDERS];
  Alarm alarm;
  int volume = VOLUME_DEFAULT;
  int focusMinutes = FOCUS_DEFAULT_MIN;
  int eyeStyle = STYLE_CLASSIC;
  char deviceToken[24] = "";   // for the web endpoints that change things
};

inline void storeLoad(Store& s) {
  Preferences p;
  p.begin("mimo3", true);
  p.getBytes("rem", s.reminders, sizeof(s.reminders));
  p.getBytes("alarm", &s.alarm, sizeof(s.alarm));
  s.volume = p.getInt("vol", VOLUME_DEFAULT);
  s.focusMinutes = p.getInt("focus", FOCUS_DEFAULT_MIN);
  s.eyeStyle = p.getInt("eyes", STYLE_CLASSIC);
  String tok = p.getString("token", "");
  strlcpy(s.deviceToken, tok.c_str(), sizeof(s.deviceToken));
  p.end();
  if (s.volume < 0 || s.volume > VOLUME_MAX) s.volume = VOLUME_DEFAULT;
  if (s.focusMinutes < 1 || s.focusMinutes > 180) s.focusMinutes = FOCUS_DEFAULT_MIN;
  if (s.eyeStyle < 0 || s.eyeStyle >= STYLE_COUNT) s.eyeStyle = STYLE_CLASSIC;
}

inline void storeSaveReminders(const Store& s) {
  Preferences p;
  p.begin("mimo3", false);
  p.putBytes("rem", s.reminders, sizeof(s.reminders));
  p.end();
}

inline void storeSaveAlarm(const Store& s) {
  Preferences p;
  p.begin("mimo3", false);
  p.putBytes("alarm", &s.alarm, sizeof(s.alarm));
  p.end();
}

inline void storeSaveInt(const char* key, int value) {
  Preferences p;
  p.begin("mimo3", false);
  p.putInt(key, value);
  p.end();
}

// The device token is made once from the chip's MAC and a random number, then kept.
inline void storeEnsureToken(Store& s) {
  if (s.deviceToken[0]) return;
  uint32_t r = esp_random();
  snprintf(s.deviceToken, sizeof(s.deviceToken), "%08lx%04llx", (unsigned long)r,
           (unsigned long long)(ESP.getEfuseMac() & 0xFFFF));
  Preferences p;
  p.begin("mimo3", false);
  p.putString("token", s.deviceToken);
  p.end();
}

// Empty slots have minute 0 and active 0. Returns the first free index, or -1.
inline int storeFreeReminder(const Store& s) {
  for (int i = 0; i < MAX_REMINDERS; i++) {
    if (!s.reminders[i].active) return i;
  }
  return -1;
}
