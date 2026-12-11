#pragma once
// Background work, so the main loop never waits:
//   audio task - plays clips, tones and speech; listens for the wake word; records commands;
//                can be interrupted by a new sound.
//   net task   - speech to text, wake-word check, the reply, its command, and text to speech.
// The main loop only posts commands and reads back UI messages through queues.

#include <LittleFS.h>
#include <stdarg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "audio.h"
#include "cloud.h"
#include "config.h"
#include "conversation.h"
#include "logic.h"
#include "provisioning.h"

// ---------- messages ----------
enum AudioKind : uint8_t {
  A_CLIP, A_PCM, A_TONE, A_SPEECH,   // A_SPEECH: play the pieces that arrive on gStreamQ
  A_CAP_TALK, A_CAP_STOP,        // manual talk (both volume buttons)
  A_COMMAND_WAIT,                // after "MIMO" was heard alone: record the command
};
enum ToneKind : uint8_t { TONE_CHIME, TONE_ALARM, TONE_LISTEN_START, TONE_LISTEN_END };

struct AudioCmd {
  AudioKind kind;
  ToneKind tone;
  uint32_t toneMs;
  char name[32];     // clip name, without /clips/ and .wav
  int16_t* pcm;      // owned by the audio task: freed after playing
  size_t samples;
};

enum JobKind : uint8_t { J_TALK, J_WAKE, J_SPEAK };
struct NetJob {
  JobKind kind;
  uint8_t* wav;      // J_TALK / J_WAKE: owned, freed by the net task
  size_t wavLen;
  char text[160];    // J_SPEAK
};

enum UiKind : uint8_t { UI_STATE, UI_STATUS, UI_MOOD, UI_HEARD, UI_REPLY, UI_COMMAND, UI_DEBUG, UI_WAKE };
struct UiMsg {
  UiKind kind;
  char text[160];
};

extern Settings settings;                 // API keys, from provisioning

static QueueHandle_t gAudioQ = nullptr;
static QueueHandle_t gNetQ = nullptr;
static QueueHandle_t gUiQ = nullptr;
static QueueHandle_t gStreamQ = nullptr;  // speech pieces: samples == 0 marks the end
static volatile bool gSpeechAbort = false;

struct StreamPiece {
  int16_t* pcm;
  size_t samples;
};
static volatile int gVolume = VOLUME_DEFAULT;
static volatile bool gListenOn = true;    // wake-word listening (turned off with "listen off")
static volatile uint32_t gTurnT0 = 0;     // start of the current turn, for the DEBUG timings

inline void uiPost(UiKind kind, const char* text) {
  if (!gUiQ) return;
  UiMsg m;
  m.kind = kind;
  strlcpy(m.text, text, sizeof(m.text));
  xQueueSend(gUiQ, &m, 0);
}

// A DEBUG line, with the time since the turn started.
inline void dbgf(const char* fmt, ...) {
  char body[120];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);
  char line[160];
  snprintf(line, sizeof(line), "+%lu ms %s", (unsigned long)(millis() - gTurnT0), body);
  uiPost(UI_DEBUG, line);
}

inline bool audioPost(const AudioCmd& c) { return gAudioQ && xQueueSend(gAudioQ, &c, 0) == pdTRUE; }

inline AudioCmd audioClip(const char* name) {
  AudioCmd c = {};
  c.kind = A_CLIP;
  strlcpy(c.name, name, sizeof(c.name));
  return c;
}

inline AudioCmd audioTone(ToneKind t, uint32_t ms) {
  AudioCmd c = {};
  c.kind = A_TONE;
  c.tone = t;
  c.toneMs = ms;
  return c;
}

// Returns false (and frees pcm) if the queue is full.
inline bool audioPlayPcm(int16_t* pcm, size_t samples) {
  AudioCmd c = {};
  c.kind = A_PCM;
  c.pcm = pcm;
  c.samples = samples;
  if (!audioPost(c)) { free(pcm); return false; }
  return true;
}

// Speak a short line (reminder, timer, break). Falls back to a chime offline or on error.
inline void netSpeak(const char* text) {
  NetJob j = {};
  j.kind = J_SPEAK;
  strlcpy(j.text, text, sizeof(j.text));
  if (gNetQ) xQueueSend(gNetQ, &j, 0);
}

static bool audioPlayTone(ToneKind kind, uint32_t ms);   // defined with the playback code below

// ---------- audio task: capture (listening and recording) ----------
enum CapKind : uint8_t { CAP_NONE, CAP_TALK, CAP_WAKE, CAP_COMMAND };

static CapKind gCap = CAP_NONE;
static int16_t* gRecBuf = nullptr;
static size_t gRecLen = 0;
static size_t gRecCap = 0;
static Vad gVad;
static uint32_t gCapStartMs = 0;
static int16_t gPre[PREROLL_SAMPLES];   // the last 300 ms of quiet, kept before speech starts
static size_t gPreLen = 0;

static void pushPreroll(const int16_t* s, size_t n) {
  if (n >= PREROLL_SAMPLES) {
    memcpy(gPre, s + n - PREROLL_SAMPLES, PREROLL_SAMPLES * sizeof(int16_t));
    gPreLen = PREROLL_SAMPLES;
    return;
  }
  size_t keep = PREROLL_SAMPLES - n;
  if (gPreLen > keep) {
    memmove(gPre, gPre + (gPreLen - keep), keep * sizeof(int16_t));
    gPreLen = keep;
  }
  memcpy(gPre + gPreLen, s, n * sizeof(int16_t));
  gPreLen += n;
}

static void appendRec(const int16_t* s, size_t n) {
  if (gRecLen + n > gRecCap) n = gRecCap - gRecLen;
  memcpy(gRecBuf + gRecLen, s, n * sizeof(int16_t));
  gRecLen += n;
}

static void audioBeginCapture(CapKind kind) {
  if (!gRecBuf) {
    gRecCap = (size_t)MIC_RATE * MAX_RECORD_SECONDS;
    gRecBuf = (int16_t*)ps_malloc(gRecCap * sizeof(int16_t));
  }
  if (!gRecBuf) {
    uiPost(UI_STATUS, "Out of memory");
    gListenOn = false;      // do not retry in a loop
    return;
  }
  gRecLen = 0;
  gVad = Vad();
  gPreLen = 0;
  gCap = kind;
  gCapStartMs = millis();
  if (kind == CAP_TALK || kind == CAP_COMMAND) {
    gTurnT0 = millis();
    uiPost(UI_STATE, "listening");
    audioPlayTone(TONE_LISTEN_START, 120);     // beep: listening starts
  }
}

// Ends the capture: wraps the audio in a WAV and hands it to the net task.
static void audioEndCapture() {
  CapKind kind = gCap;
  gCap = CAP_NONE;
  if (kind == CAP_TALK || kind == CAP_COMMAND) audioPlayTone(TONE_LISTEN_END, 120);   // beep: listening stops
  if (gRecLen < MIC_RATE / 3) {          // under about 0.3 s: nothing to send
    if (kind != CAP_WAKE) uiPost(UI_STATUS, "Too short, hold a little longer");
    uiPost(UI_STATE, "idle");
    return;
  }
  size_t dataBytes = gRecLen * sizeof(int16_t);
  uint8_t* wav = (uint8_t*)ps_malloc(44 + dataBytes);
  if (!wav) {
    uiPost(UI_STATUS, "Out of memory");
    uiPost(UI_STATE, "idle");
    return;
  }
  writeWavHeader(wav, dataBytes, MIC_RATE);
  memcpy(wav + 44, gRecBuf, dataBytes);
  NetJob j = {};
  j.kind = (kind == CAP_WAKE) ? J_WAKE : J_TALK;
  j.wav = wav;
  j.wavLen = 44 + dataBytes;
  if (!gNetQ || xQueueSend(gNetQ, &j, 0) != pdTRUE) {
    free(wav);
    uiPost(UI_STATUS, "Busy, try again");
    uiPost(UI_STATE, "idle");
  }
}

// Reads one chunk while capturing: speech start and end come from the voice activity detector.
static void audioCaptureChunk() {
  int16_t chunk[256];
  size_t n = micReadChunk(chunk, 256, 20);
  if (n == 0) return;
  uint32_t elapsed = millis() - gCapStartMs;

  if (gCap == CAP_TALK) {                // manual talk: ends on release or the time limit
    appendRec(chunk, n);
    if (elapsed > MAX_RECORD_SECONDS * 1000UL || gRecLen + 256 >= gRecCap) audioEndCapture();
    return;
  }

  uint32_t chunkMs = (uint32_t)(n * 1000 / MIC_RATE);
  VadEvent ev = vadFeed(gVad, rms16(chunk, n), chunkMs);
  if (ev == VAD_START) {
    if (gCap == CAP_WAKE) {
      appendRec(gPre, gPreLen);
      gTurnT0 = millis();
    }
    appendRec(chunk, n);
  } else if (gVad.inSpeech) {
    appendRec(chunk, n);
  } else if (gCap == CAP_WAKE) {
    pushPreroll(chunk, n);
  }

  if (ev == VAD_END) {
    audioEndCapture();
    return;
  }
  if (gRecLen >= (size_t)LISTEN_MAX_MS * MIC_RATE / 1000 || gRecLen + 256 >= gRecCap) {
    audioEndCapture();
    return;
  }
  if (gCap == CAP_COMMAND && !gVad.inSpeech && gRecLen == 0 && elapsed > COMMAND_WAIT_MS) {
    gCap = CAP_NONE;                     // nothing said after "MIMO": give up quietly
    audioPlayTone(TONE_LISTEN_END, 120);
    uiPost(UI_STATE, "idle");
  }
}

// ---------- audio task: playback ----------
static uint8_t gCarryValid = 0;
static AudioCmd gCarry;

// Plays PCM at the current volume. Returns false if a new command interrupted it.
static bool audioPlayPcmNow(const int16_t* pcm, size_t n) {
  size_t pos = 0;
  int stalls = 0;
  while (pos < n) {
    AudioCmd next;
    if (xQueueReceive(gAudioQ, &next, 0) == pdTRUE) {
      gCarry = next;
      gCarryValid = 1;
      return false;
    }
    size_t w = spkWriteChunk(pcm + pos, n - pos, volumeGain(gVolume), 50);
    if (w == 0 && ++stalls > 40) return false;   // the amplifier stopped taking data
    pos += w;
  }
  return true;
}

// Plays a clip from LittleFS: /clips/<name>.wav, 16-bit mono at TTS_RATE, with a 44-byte header.
static bool audioPlayClip(const char* name) {
  char path[64];
  snprintf(path, sizeof(path), "/clips/%s.wav", name);
  File f = LittleFS.open(path, "r");
  if (!f) {
    Serial.printf("EV ERROR clip missing %s\n", name);
    return true;
  }
  f.seek(44);
  int16_t buf[256];
  bool completed = true;
  while (f.available()) {
    AudioCmd next;
    if (xQueueReceive(gAudioQ, &next, 0) == pdTRUE) {
      gCarry = next;
      gCarryValid = 1;
      completed = false;
      break;
    }
    size_t got = f.read((uint8_t*)buf, sizeof(buf)) / sizeof(int16_t);
    size_t pos = 0;
    while (pos < got) {
      size_t w = spkWriteChunk(buf + pos, got - pos, volumeGain(gVolume), 50);
      if (w == 0) { completed = false; break; }
      pos += w;
    }
    if (!completed) break;
  }
  f.close();
  return completed;
}

// A tone that is a sequence of notes. Alarm alternates 800/1200 Hz every 300 ms; chime rises.
static bool audioPlayTone(ToneKind kind, uint32_t ms) {
  static const uint32_t CHIME[4] = {523, 659, 784, 1047};
  uint32_t n = 0;
  int16_t buf[256];
  while (n < ms * TTS_RATE / 1000) {
    AudioCmd next;
    if (xQueueReceive(gAudioQ, &next, 0) == pdTRUE) {
      gCarry = next;
      gCarryValid = 1;
      return false;
    }
    uint32_t t = (uint32_t)((uint64_t)n * 1000 / TTS_RATE);
    uint32_t freq = (kind == TONE_ALARM) ? (((t / 300) % 2) ? 1200 : 800)
                  : (kind == TONE_LISTEN_START) ? 1000
                  : (kind == TONE_LISTEN_END) ? 600
                  : CHIME[(t / 250) % 4];
    for (int i = 0; i < 256; i++) buf[i] = toneSample(n + i, freq, TTS_RATE, 9000);
    size_t pos = 0;
    while (pos < 256) {
      size_t w = spkWriteChunk(buf + pos, 256 - pos, volumeGain(gVolume), 50);
      if (w == 0) return false;
      pos += w;
    }
    n += 256;
  }
  return true;
}

// Robotic voice: ring modulation with a sine, then coarse levels. The phase carries across pieces.
static uint32_t gRobotPhase = 0;
static void robotVoice(int16_t* s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    float carrier = sinf(2.0f * 3.14159265f * ROBOT_CARRIER_HZ * (float)(gRobotPhase + i) / TTS_RATE);
    int v = (int)((float)s[i] * carrier);
    int q = abs(v) / ROBOT_STEP * ROBOT_STEP;
    v = v >= 0 ? q : -q;
    s[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
  }
  gRobotPhase += n;
}

// Plays speech pieces as they arrive. A new command in gAudioQ stops it; the rest is drained.
static void audioPlaySpeech() {
  uint32_t t0 = millis();
  gRobotPhase = 0;
  size_t played = 0;
  bool first = true;
  bool interrupted = false;
  for (;;) {
    StreamPiece p;
    if (xQueueReceive(gStreamQ, &p, pdMS_TO_TICKS(8000)) != pdTRUE) break;   // silence for 8 s: give up
    if (p.samples == 0) break;                                              // the end
    if (interrupted || uxQueueMessagesWaiting(gAudioQ) > 0) {
      interrupted = true;                                                   // keep draining, play nothing
      free(p.pcm);
      continue;
    }
    if (first) {
      first = false;
      dbgf("first speech audio after %lu ms", (unsigned long)(millis() - t0));
    }
    if (ROBOT_VOICE_ON) robotVoice(p.pcm, p.samples);
    size_t pos = 0;
    while (pos < p.samples) {
      size_t w = spkWriteChunk(p.pcm + pos, p.samples - pos, volumeGain(gVolume), 50);
      if (w == 0) { interrupted = true; break; }
      pos += w;
    }
    played += p.samples;
    free(p.pcm);
  }
  if (played == 0 && !interrupted) audioPlayTone(TONE_CHIME, 800);       // no audio came: a chime
  dbgf("speech finished after %lu ms, %u samples", (unsigned long)(millis() - t0), (unsigned)played);
}

static void audioDispatch(const AudioCmd& c) {
  switch (c.kind) {
    case A_CAP_TALK:
      if (gCap != CAP_COMMAND) audioBeginCapture(CAP_TALK);
      break;
    case A_CAP_STOP:
      if (gCap == CAP_TALK) audioEndCapture();
      break;
    case A_COMMAND_WAIT:
      audioBeginCapture(CAP_COMMAND);
      break;
    case A_CLIP:
      if (gCap == CAP_WAKE) gCap = CAP_NONE;     // playing a sound stops listening for a moment
      audioPlayClip(c.name);
      break;
    case A_PCM:
      if (gCap == CAP_WAKE) gCap = CAP_NONE;
      audioPlayPcmNow(c.pcm, c.samples);
      free(c.pcm);
      break;
    case A_SPEECH:
      if (gCap == CAP_WAKE) gCap = CAP_NONE;
      audioPlaySpeech();
      break;
    case A_TONE:
      if (gCap == CAP_WAKE) gCap = CAP_NONE;
      audioPlayTone(c.tone, c.toneMs);
      break;
  }
}

static void audioTask(void*) {
  AudioCmd c;
  for (;;) {
    if (gCarryValid) {
      c = gCarry;
      gCarryValid = 0;
      audioDispatch(c);
      continue;
    }
    if (gCap == CAP_WAKE && !gListenOn) gCap = CAP_NONE;     // "listen off" stops a capture in progress
    if (gCap == CAP_NONE && gListenOn) audioBeginCapture(CAP_WAKE);
    if (gCap != CAP_NONE) {
      if (xQueueReceive(gAudioQ, &c, 0) == pdTRUE) audioDispatch(c);
      else audioCaptureChunk();
      continue;
    }
    if (xQueueReceive(gAudioQ, &c, pdMS_TO_TICKS(50)) == pdTRUE) audioDispatch(c);
  }
}

// ---------- net task ----------
static bool wavIsSilent(const uint8_t* wav, size_t len) {
  if (len <= 44) return true;
  return peak16((const int16_t*)(wav + 44), (len - 44) / 2) < WAKE_SILENCE_PEAK;
}

// Gets each piece of speech from the cloud and queues it for the audio task.
static bool speechSink(int16_t* pcm, size_t samples, void*) {
  if (gSpeechAbort) {
    free(pcm);
    return false;
  }
  StreamPiece p = {pcm, samples};
  if (xQueueSend(gStreamQ, &p, pdMS_TO_TICKS(5000)) != pdTRUE) {
    free(pcm);
    return false;
  }
  return true;
}

// Speaks text as the audio streams in, instead of waiting for the whole clip.
static void netSpeakStreamed(const String& text) {
  gSpeechAbort = false;
  AudioCmd c = {};
  c.kind = A_SPEECH;
  audioPost(c);                                  // the audio task starts taking pieces
  cloudSpeakStream(settings.geminiKey, text, speechSink, nullptr);
  StreamPiece end = {nullptr, 0};
  xQueueSend(gStreamQ, &end, pdMS_TO_TICKS(5000));
}

// The text is in: reply, command, speech.
static void netHandleText(const String& heard) {
  if (heard.length() == 0) {
    dbgf("nothing heard");
    uiPost(UI_STATUS, "Didn't catch that");
    uiPost(UI_STATE, "idle");
    return;
  }
  uiPost(UI_HEARD, heard.c_str());

  if (WiFi.status() != WL_CONNECTED) {
    uiPost(UI_STATUS, "No internet. Try again later.");
    audioPost(audioClip("offline_en"));
    uiPost(UI_STATE, "offline");
    return;
  }

  conversationExpireIfIdle(millis());
  Reply reply;
  uint32_t t = millis();
  if (!cloudThink(settings.groqKey, heard, reply)) {
    uiPost(UI_STATUS, "Brain offline. Try again.");
    audioPost(audioClip("offline_en"));
    uiPost(UI_STATE, "offline");
    return;
  }
  dbgf("reply took %lu ms", (unsigned long)(millis() - t));
  dbgf("says (%s): %s", reply.emotion.c_str(), reply.text.c_str());
  conversationRecord(heard, reply.text, millis());
  uiPost(UI_MOOD, reply.emotion.c_str());
  uiPost(UI_REPLY, reply.text.c_str());
  if (reply.command.length()) uiPost(UI_COMMAND, reply.command.c_str());   // the main loop checks it

  netSpeakStreamed(String(reply.text.c_str()));
  uiPost(UI_STATE, "idle");
}

static void netHandleTalk(NetJob& j) {
  uiPost(UI_STATE, "thinking");
  if (wavIsSilent(j.wav, j.wavLen)) {
    free(j.wav);
    dbgf("silence, not sent to speech-to-text");
    uiPost(UI_STATUS, "Didn't catch that");
    uiPost(UI_STATE, "idle");
    return;
  }
  uint32_t t = millis();
  String heard = (WiFi.status() == WL_CONNECTED) ? cloudSpeechToText(settings.groqKey, j.wav, j.wavLen) : String();
  free(j.wav);
  dbgf("speech-to-text took %lu ms, heard: %s", (unsigned long)(millis() - t), heard.c_str());
  if (WiFi.status() != WL_CONNECTED) {
    uiPost(UI_STATUS, "No internet. Try again later.");
    audioPost(audioClip("offline_en"));
    uiPost(UI_STATE, "offline");
    return;
  }
  netHandleText(heard);
}

// Wake-word check: the utterance heard while listening. Only "MIMO ..." goes on.
static void netHandleWake(NetJob& j) {
  if (WiFi.status() != WL_CONNECTED || wavIsSilent(j.wav, j.wavLen)) {
    free(j.wav);
    return;
  }
  uint32_t t = millis();
  const size_t samples = (j.wavLen - 44) / 2;
  const int peak = peak16((const int16_t*)(j.wav + 44), samples);
  const int rms = rms16((const int16_t*)(j.wav + 44), samples);
  String heard = cloudSpeechToText(settings.groqKey, j.wav, j.wavLen);
  free(j.wav);
  dbgf("listened (%lu ms, peak %d, rms %d): %s", (unsigned long)(millis() - t), peak, rms, heard.c_str());

  char rest[160];
  if (!wakeMatch(heard.c_str(), rest, sizeof(rest))) return;   // not addressed to MIMO

  dbgf("wake word heard");
  uiPost(UI_WAKE, "");
  audioPost(audioTone(TONE_CHIME, 150));
  if (rest[0]) {
    netHandleText(String(rest));                              // "MIMO, what time is it"
  } else {
    AudioCmd c = {};
    c.kind = A_COMMAND_WAIT;                                  // "MIMO" alone: record the command next
    audioPost(c);
  }
}

static void netHandleSpeak(const char* text) {
  if (WiFi.status() != WL_CONNECTED) {     // offline: a chime instead of speech
    audioPost(audioTone(TONE_CHIME, 800));
    return;
  }
  netSpeakStreamed(String(text));
}

static void netTask(void*) {
  NetJob j;
  for (;;) {
    if (xQueueReceive(gNetQ, &j, portMAX_DELAY) != pdTRUE) continue;
    if (j.kind == J_TALK) netHandleTalk(j);
    else if (j.kind == J_WAKE) netHandleWake(j);
    else netHandleSpeak(j.text);
  }
}

// Call once after Wi-Fi and the keys are ready.
inline void jobsStart() {
  gAudioQ = xQueueCreate(8, sizeof(AudioCmd));
  gNetQ = xQueueCreate(4, sizeof(NetJob));
  gUiQ = xQueueCreate(16, sizeof(UiMsg));
  gStreamQ = xQueueCreate(16, sizeof(StreamPiece));
  xTaskCreatePinnedToCore(audioTask, "audio", 6144, nullptr, 3, nullptr, 0);
  xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 2, nullptr, 0);
}
