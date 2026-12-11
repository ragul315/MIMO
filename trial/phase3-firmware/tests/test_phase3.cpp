// Host tests for the pure logic in logic.h (reminders, timer, commands, eyes, audio maths).
// Run with tests/run_in_docker.sh.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "Arduino.h"  // host shim: String = std::string
#include "logic.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                  \
  do {                                                               \
    checks++;                                                        \
    if (!(cond)) {                                                   \
      failures++;                                                    \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                \
  } while (0)

static uint32_t le32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t le16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }

// ---------- time of day ----------
static void testParseHHMM() {
  int m = -1;
  CHECK(parseHHMM("7:05", m) && m == 7 * 60 + 5);
  CHECK(parseHHMM("07:05", m) && m == 7 * 60 + 5);
  CHECK(parseHHMM("19:30", m) && m == 19 * 60 + 30);
  CHECK(parseHHMM("00:00", m) && m == 0);
  CHECK(parseHHMM("23:59", m) && m == 1439);
  CHECK(!parseHHMM("24:00", m));
  CHECK(!parseHHMM("12:60", m));
  CHECK(!parseHHMM("1230", m));
  CHECK(!parseHHMM("ab:cd", m));
  CHECK(!parseHHMM("", m));
  char out[8];
  formatHHMM(7 * 60 + 5, out, sizeof(out));
  CHECK(!strcmp(out, "07:05"));
}

// ---------- reminders and alarms ----------
static void testSlotDue() {
  int32_t lastDay = -1;
  // Fires at its minute, once per day.
  CHECK(!slotDue(true, 480, lastDay, 479, 10));
  CHECK(slotDue(true, 480, lastDay, 480, 10));
  CHECK(!slotDue(true, 480, lastDay, 480, 10));   // same day: no repeat
  CHECK(!slotDue(true, 480, lastDay, 481, 10));
  CHECK(slotDue(true, 480, lastDay, 480, 11));    // next day: fires again
  // Inactive never fires.
  int32_t d2 = -1;
  CHECK(!slotDue(false, 480, d2, 480, 10));
}

// ---------- focus timer ----------
static void testRemaining() {
  CHECK(remainingMs(10000, 4000) == 6000);
  CHECK(remainingMs(10000, 10000) == 0);
  CHECK(remainingMs(10000, 12000) == 0);
  // Wrap-around: end just past the 32-bit limit, now just before it.
  uint32_t end = 5;
  uint32_t now = 0xFFFFFFF0u;
  CHECK(remainingMs(end, now) == 21);
}

// ---------- commands ----------
static void testCommands() {
  Command c;
  CHECK(parseCommand("a take a break now", c) && c.type == C_ALERT && !strcmp(c.text, "take a break now"));
  CHECK(parseCommand("A  Hello", c) && c.type == C_ALERT && !strcmp(c.text, "Hello"));
  CHECK(parseCommand("a", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("k", c) && c.type == C_CLEAR_ALERT);
  CHECK(parseCommand("help", c) && c.type == C_HELP);
  CHECK(parseCommand("status\r\n", c) && c.type == C_STATUS);

  CHECK(parseCommand("focus", c) && c.type == C_FOCUS_START && c.num == FOCUS_DEFAULT_MIN);
  CHECK(parseCommand("focus 25", c) && c.type == C_FOCUS_START && c.num == 25);
  CHECK(parseCommand("focus stop", c) && c.type == C_FOCUS_STOP);
  CHECK(parseCommand("focus 0", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("focus 999", c) && c.type == C_UNKNOWN);

  CHECK(parseCommand("remind 19:30 call mum", c) && c.type == C_REMIND_ADD);
  CHECK(c.minute == 19 * 60 + 30 && !strcmp(c.text, "call mum"));
  CHECK(parseCommand("remind 25:00 nope", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("remind 07:00", c) && c.type == C_UNKNOWN);   // no text
  CHECK(parseCommand("reminders", c) && c.type == C_REMIND_LIST);
  CHECK(parseCommand("del 3", c) && c.type == C_REMIND_DEL && c.num == 3);
  CHECK(parseCommand("del 9", c) && c.type == C_UNKNOWN);

  CHECK(parseCommand("alarm 06:45", c) && c.type == C_ALARM_SET && c.minute == 6 * 60 + 45);
  CHECK(parseCommand("alarm off", c) && c.type == C_ALARM_OFF);
  CHECK(parseCommand("alarm soon", c) && c.type == C_UNKNOWN);

  CHECK(parseCommand("vol 7", c) && c.type == C_VOLUME && c.num == 7);
  CHECK(parseCommand("vol x", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("mood happy", c) && c.type == C_MOOD && !strcmp(c.text, "happy"));
  CHECK(parseCommand("eyes 2", c) && c.type == C_EYES && c.num == 2);
  CHECK(parseCommand("eyes 5", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("play offline_en", c) && c.type == C_PLAY && !strcmp(c.text, "offline_en"));

  CHECK(parseCommand("banana", c) && c.type == C_UNKNOWN);
  CHECK(!parseCommand("   ", c));
}

// ---------- eyes ----------
static void testEyeGeometry() {
  for (int style = 0; style < STYLE_COUNT; style++) {
    for (int side = -1; side <= 1; side += 2) {
      Rect open = eyeBody(side, 1.0f, style);
      Rect shut = eyeBody(side, 0.0f, style);
      CHECK(open.x >= 0 && open.x + open.w <= 128);
      CHECK(open.y >= 0 && open.y + open.h <= 64);
      CHECK(shut.h <= open.h);
      CHECK(shut.h >= 2);
      Rect p;
      if (pupilRect(open, style, 0, 0, p)) {
        // The pupil stays inside the eye body, whatever the look direction.
        for (float lx = -1; lx <= 1; lx += 0.5f) {
          for (float ly = -1; ly <= 1; ly += 0.5f) {
            Rect q;
            CHECK(pupilRect(open, style, lx, ly, q));
            CHECK(q.x >= open.x && q.x + q.w <= open.x + open.w);
            CHECK(q.y >= open.y && q.y + q.h <= open.y + open.h);
          }
        }
      }
    }
  }
  Rect p;
  CHECK(!pupilRect(eyeBody(-1, 1, STYLE_ROBOT), STYLE_ROBOT, 0, 0, p));   // robot: no pupil
}

static void testEyeAnimation() {
  EyeAnim a;
  eyeAnimInit(a, 0, 12345);
  float open = 0, lx = 0, ly = 0;
  int blinks = 0;
  bool wasClosed = false;
  float minOpen = 9, maxOpen = -9;
  for (uint32_t t = 0; t < 60000; t += 40) {
    eyeAnimTick(a, t, MOOD_NEUTRAL, open, lx, ly);
    CHECK(open >= 0.0f && open <= 1.3f);
    CHECK(lx >= -1.0f && lx <= 1.0f);
    if (open < minOpen) minOpen = open;
    if (open > maxOpen) maxOpen = open;
    bool closed = open < 0.25f;
    if (closed && !wasClosed) blinks++;
    wasClosed = closed;
  }
  CHECK(blinks >= 5);                  // a minute of idle eyes blinks several times
  CHECK(maxOpen > 0.9f);               // they do open fully
  CHECK(minOpen < 0.35f);              // and close during a blink

  // Happy eyes stay narrower than neutral ones on average.
  EyeAnim h, n;
  eyeAnimInit(h, 0, 7);
  eyeAnimInit(n, 0, 7);
  float hs = 0, ns = 0;
  int samples = 0;
  for (uint32_t t = 0; t < 8000; t += 40) {
    float o1, o2, x1, x2, y1, y2;
    eyeAnimTick(h, t, MOOD_HAPPY, o1, x1, y1);
    eyeAnimTick(n, t, MOOD_NEUTRAL, o2, x2, y2);
    if (t > 2000) { hs += o1; ns += o2; samples++; }
  }
  CHECK(hs / samples < ns / samples);

  // Spring moves toward the target and settles.
  Spring s = {0.0f, 0.0f};
  for (int i = 0; i < 300; i++) springStep(s, 1.0f, 0.35f, 0.6f);
  CHECK(std::fabs(s.x - 1.0f) < 0.01f);
}

// ---------- audio maths ----------
static void testAudio() {
  CHECK(volumeGain(0) == 0.0f);
  CHECK(volumeGain(VOLUME_MAX) == 1.0f);
  CHECK(volumeGain(-3) == 0.0f && volumeGain(VOLUME_MAX + 4) == 1.0f);
  CHECK(stepVolume(VOLUME_MAX, 1) == VOLUME_MAX && stepVolume(0, -1) == 0);
  CHECK(scaleSample(20000, 1.0f) == 20000);
  CHECK(scaleSample(20000, 0.5f) == 10000);
  CHECK(scaleSample(-32768, 1.0f) == -32768);
  CHECK(scaleSample(30000, 2.0f) == 32767);            // clipped, not wrapped
  CHECK(micSampleTo16((int32_t)0x7FFF0000) == 32767);
  CHECK(micSampleTo16((int32_t)0x80000000) == -32768);

  uint8_t h[44];
  writeWavHeader(h, 48000, 24000);
  CHECK(memcmp(h, "RIFF", 4) == 0 && le32(h + 4) == 36 + 48000);
  CHECK(memcmp(h + 8, "WAVEfmt ", 8) == 0);
  CHECK(le16(h + 22) == 1 && le32(h + 24) == 24000 && le32(h + 28) == 48000);
  CHECK(le16(h + 34) == 16 && memcmp(h + 36, "data", 4) == 0 && le32(h + 40) == 48000);

  // A tone's samples stay within the requested amplitude.
  int16_t peak = 0;
  for (uint32_t n = 0; n < 2400; n++) {
    int16_t s = toneSample(n, 800, TTS_RATE, 9000);
    if (std::abs(s) > peak) peak = (int16_t)std::abs(s);
  }
  CHECK(peak > 8000 && peak <= 9000);
}

static void testParseReply() {
  Reply r;
  CHECK(parseReplyJson(R"({"reply":"Hi","emotion":"happy"})", r) && r.emotion == "happy");
  CHECK(parseReplyJson(R"({"reply":"Hi","emotion":"angry"})", r) && r.emotion == "neutral");
  CHECK(!parseReplyJson(R"({"reply":"","emotion":"happy"})", r));
  CHECK(!parseReplyJson("broken", r));
}

// ---------- wake word, voice activity, timer and listen commands ----------
static void testWakeWord() {
  char rest[160];
  CHECK(wakeMatch("MIMO what time is it", rest, sizeof(rest)) && !strcmp(rest, "what time is it"));
  CHECK(wakeMatch("Mimo, set a timer", rest, sizeof(rest)) && !strcmp(rest, "set a timer"));
  CHECK(wakeMatch("hey mymo.", rest, sizeof(rest)) && rest[0] == '\0');   // alone: rest is empty
  CHECK(wakeMatch("Meemaw, what time is it", rest, sizeof(rest)) && !strcmp(rest, "what time is it"));
  CHECK(wakeMatch("Mimo", rest, sizeof(rest)) && rest[0] == '\0');
  CHECK(!wakeMatch("hello there", rest, sizeof(rest)));
  CHECK(!wakeMatch("mimosa salad", rest, sizeof(rest)));                  // whole word only
  CHECK(!wakeMatch("the mimos", rest, sizeof(rest)));
  CHECK(!wakeMatch("", rest, sizeof(rest)));
}

static void testVad() {
  Vad v;
  // Loud for 300 ms starts speech; the start is reported once.
  int starts = 0, ends = 0;
  for (int i = 0; i < 3; i++) if (vadFeed(v, 3000, 100) == VAD_START) starts++;
  CHECK(starts == 1 && v.inSpeech);
  // Quiet for 700 ms ends it.
  for (int i = 0; i < 8; i++) if (vadFeed(v, 100, 100) == VAD_END) ends++;   // 800 ms of quiet
  CHECK(ends == 1 && !v.inSpeech);
  // A short click (100 ms) is not speech.
  Vad w;
  int clickStarts = 0;
  for (int i = 0; i < 1; i++) if (vadFeed(w, 3000, 100) == VAD_START) clickStarts++;
  for (int i = 0; i < 5; i++) vadFeed(w, 100, 100);
  CHECK(clickStarts == 0 && !w.inSpeech);
}

static void testLevels() {
  int16_t quiet[100], loud[100];
  for (int i = 0; i < 100; i++) { quiet[i] = 0; loud[i] = (i % 2) ? 10000 : -10000; }
  CHECK(rms16(quiet, 100) == 0);
  CHECK(rms16(loud, 100) == 10000);
  CHECK(peak16(loud, 100) == 10000);
  CHECK(peak16(quiet, 100) == 0);
  int16_t edge[2] = {-32768, 0};
  CHECK(peak16(edge, 2) == 32768);
}

static void testTimerAndListenCommands() {
  Command c;
  CHECK(parseCommand("timer 10", c) && c.type == C_TIMER && c.num == 10);
  CHECK(parseCommand("timer 0", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("timer 99999", c) && c.type == C_UNKNOWN);
  CHECK(parseCommand("listen off", c) && c.type == C_LISTEN && c.num == 0);
  CHECK(parseCommand("listen on", c) && c.type == C_LISTEN && c.num == 1);
  CHECK(parseCommand("listen maybe", c) && c.type == C_UNKNOWN);
}

static void testReplyCommandsAndParse() {
  Reply r;
  CHECK(parseReplyJson(R"({"reply":"Timer set.","emotion":"happy","command":"timer 10"})", r));
  CHECK(r.command == "timer 10");
  CHECK(parseReplyJson(R"({"reply":"Hi.","emotion":"happy"})", r));
  CHECK(r.command.length() == 0);
  CHECK(isAllowedReplyCommand("timer 10"));
  CHECK(isAllowedReplyCommand("remind 19:30 call"));
  CHECK(!isAllowedReplyCommand("reboot now"));
  CHECK(!isAllowedReplyCommand("timer"));
}

int main() {
  testWakeWord();
  testVad();
  testLevels();
  testTimerAndListenCommands();
  testReplyCommandsAndParse();
  testParseHHMM();
  testSlotDue();
  testRemaining();
  testCommands();
  testEyeGeometry();
  testEyeAnimation();
  testAudio();
  testParseReply();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
