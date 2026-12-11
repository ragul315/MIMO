#pragma once
// Pure logic with no hardware calls, so it can be tested on the PC (see tests/).

#include <ArduinoJson.h>
#include <stdint.h>
#include <string.h>
#include "config.h"

struct Reply {
  String text;
  String emotion;
};

inline bool isValidEmotion(const String& e) {
  return e == "neutral" || e == "happy" || e == "sad" || e == "surprised" ||
         e == "thinking" || e == "sleepy";
}

// Parses the LLM's content string: {"reply": "...", "emotion": "..."}.
// Unknown emotions become "neutral". Returns false if there is no reply text.
inline bool parseReplyJson(const String& content, Reply& out) {
  JsonDocument doc;
  if (deserializeJson(doc, content)) return false;
  out.text = doc["reply"].as<String>();
  String e = doc["emotion"].as<String>();
  out.emotion = isValidEmotion(e) ? e : String("neutral");
  return out.text.length() > 0;
}

// Writes a 44-byte WAV header for 16-bit mono PCM with `dataBytes` of audio.
inline void writeWavHeader(uint8_t* h, uint32_t dataBytes, uint32_t rate) {
  auto put32 = [&](int off, uint32_t v) { memcpy(h + off, &v, 4); };
  auto put16 = [&](int off, uint16_t v) { memcpy(h + off, &v, 2); };
  memcpy(h, "RIFF", 4);
  put32(4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(16, 16);            // fmt chunk size
  put16(20, 1);             // PCM
  put16(22, 1);             // mono
  put32(24, rate);
  put32(28, rate * 2);      // byte rate
  put16(32, 2);             // block align
  put16(34, 16);            // bits per sample
  memcpy(h + 36, "data", 4);
  put32(40, dataBytes);
}

// Volume 0..VOLUME_MAX to a gain 0.0..1.0.
inline float volumeGain(int volume) {
  if (volume < 0) volume = 0;
  if (volume > VOLUME_MAX) volume = VOLUME_MAX;
  return volume / (float)VOLUME_MAX;
}

// Clamped volume step, used by the volume buttons.
inline int stepVolume(int volume, int delta) {
  int v = volume + delta;
  if (v < 0) return 0;
  if (v > VOLUME_MAX) return VOLUME_MAX;
  return v;
}

// Converts a 24-bit sample left-justified in a 32-bit I2S slot to 16-bit (the mic path).
inline int16_t micSampleTo16(int32_t raw) { return (int16_t)(raw >> 16); }
