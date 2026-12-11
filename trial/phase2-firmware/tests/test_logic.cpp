// Host tests for the hardware-free logic in logic.h and conversation.h.
// Build and run with tests/run_in_docker.sh (or any g++ with the ArduinoJson include path).

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "Arduino.h"  // host shim: String = std::string
#include "logic.h"
#include "conversation.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                     \
  do {                                                                  \
    checks++;                                                           \
    if (!(cond)) {                                                      \
      failures++;                                                       \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
    }                                                                   \
  } while (0)

static uint32_t le32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t le16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }

// ---------- reply parsing ----------
static void testParseReply() {
  Reply r;
  CHECK(parseReplyJson(R"({"reply":"Hello there","emotion":"happy"})", r));
  CHECK(r.text == "Hello there");
  CHECK(r.emotion == "happy");

  // Tamil text survives as UTF-8.
  CHECK(parseReplyJson(R"({"reply":"வணக்கம்","emotion":"sad"})", r));
  CHECK(r.text == "வணக்கம்");
  CHECK(r.emotion == "sad");

  // Unknown emotion falls back to neutral.
  CHECK(parseReplyJson(R"({"reply":"ok","emotion":"angry"})", r));
  CHECK(r.emotion == "neutral");

  // Missing emotion falls back to neutral.
  CHECK(parseReplyJson(R"({"reply":"ok"})", r));
  CHECK(r.emotion == "neutral");

  // Empty reply is rejected.
  CHECK(!parseReplyJson(R"({"reply":"","emotion":"happy"})", r));

  // Malformed JSON is rejected.
  CHECK(!parseReplyJson("not json", r));
  CHECK(!parseReplyJson(R"({"reply":"unterminated)", r));
}

static void testEmotionValidation() {
  CHECK(isValidEmotion("neutral"));
  CHECK(isValidEmotion("happy"));
  CHECK(isValidEmotion("sad"));
  CHECK(isValidEmotion("surprised"));
  CHECK(isValidEmotion("thinking"));
  CHECK(isValidEmotion("sleepy"));
  CHECK(!isValidEmotion("Happy"));   // case matters
  CHECK(!isValidEmotion(""));
}

// ---------- WAV header ----------
static void testWavHeader() {
  const uint32_t samples = 16000;             // one second at 16 kHz
  const uint32_t dataBytes = samples * 2;
  uint8_t h[44];
  writeWavHeader(h, dataBytes, 16000);

  CHECK(memcmp(h, "RIFF", 4) == 0);
  CHECK(le32(h + 4) == 36 + dataBytes);
  CHECK(memcmp(h + 8, "WAVE", 4) == 0);
  CHECK(memcmp(h + 12, "fmt ", 4) == 0);
  CHECK(le32(h + 16) == 16);                  // fmt size
  CHECK(le16(h + 20) == 1);                   // PCM
  CHECK(le16(h + 22) == 1);                   // mono
  CHECK(le32(h + 24) == 16000);               // sample rate
  CHECK(le32(h + 28) == 32000);               // byte rate
  CHECK(le16(h + 32) == 2);                   // block align
  CHECK(le16(h + 34) == 16);                  // bits per sample
  CHECK(memcmp(h + 36, "data", 4) == 0);
  CHECK(le32(h + 40) == dataBytes);

  // Same header at the TTS rate.
  writeWavHeader(h, 48000, 24000);
  CHECK(le32(h + 24) == 24000);
  CHECK(le32(h + 28) == 48000);
}

// ---------- volume ----------
static void testVolume() {
  CHECK(volumeGain(0) == 0.0f);
  CHECK(volumeGain(VOLUME_MAX) == 1.0f);
  CHECK(std::fabs(volumeGain(VOLUME_DEFAULT) - (VOLUME_DEFAULT / (float)VOLUME_MAX)) < 1e-6f);
  CHECK(volumeGain(-3) == 0.0f);              // clamped
  CHECK(volumeGain(VOLUME_MAX + 5) == 1.0f);  // clamped

  CHECK(stepVolume(5, 1) == 6);
  CHECK(stepVolume(5, -1) == 4);
  CHECK(stepVolume(VOLUME_MAX, 1) == VOLUME_MAX);  // no going past max
  CHECK(stepVolume(0, -1) == 0);                   // no going below zero
}

// ---------- microphone sample conversion ----------
static void testMicSample() {
  // INMP441: 24-bit sample in the top 24 bits of a 32-bit slot.
  CHECK(micSampleTo16(0) == 0);
  CHECK(micSampleTo16((int32_t)0x7FFFFF00) == 32767);     // full-scale positive
  CHECK(micSampleTo16((int32_t)0x80000000) == -32768);    // full-scale negative
  CHECK(micSampleTo16((int32_t)0x40000000) == 16384);     // half scale
  // A sample just under full scale must not overflow (the old >> 14 did).
  CHECK(micSampleTo16((int32_t)0x7FFF0000) == 32767);
}

// ---------- conversation memory ----------
static void testConversation() {
  conversationReset();
  unsigned long t0 = 1000;
  conversationRecord("hi", "hello", t0);
  CHECK(conversationTurns().size() == 2);

  // Still inside the window: history kept.
  conversationExpireIfIdle(t0 + RESET_AFTER_MS);
  CHECK(conversationTurns().size() == 2);

  // Past the window: history cleared.
  conversationExpireIfIdle(t0 + RESET_AFTER_MS + 1);
  CHECK(conversationTurns().empty());

  // History is capped at MAX_HISTORY messages (oldest dropped).
  conversationReset();
  for (int i = 0; i < 10; i++) {
    conversationRecord("q" + std::to_string(i), "a" + std::to_string(i), t0 + i);
  }
  CHECK(conversationTurns().size() == (size_t)MAX_HISTORY);
  CHECK(conversationTurns().back().content == "a9");
  CHECK(conversationTurns().front().role == "user" || conversationTurns().front().role == "assistant");

  // Reset clears everything.
  conversationReset();
  CHECK(conversationTurns().empty());

  // Three minutes is the configured reset window.
  CHECK(RESET_AFTER_MS == 180000UL);
}

int main() {
  testParseReply();
  testEmotionValidation();
  testWavHeader();
  testVolume();
  testMicSample();
  testConversation();

  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
