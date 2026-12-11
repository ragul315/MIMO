#pragma once
// Cloud calls: Groq Whisper (speech to text), Groq gpt-oss-20b (reply + emotion), Gemini TTS (speech).
// Mirrors trial/phase0/mimo.py. NOT TESTED ON HARDWARE YET.
//
// TLS: certificates are NOT verified here (setInsecure). Before release, pin the root CA
// for api.groq.com and generativelanguage.googleapis.com.

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <mbedtls/base64.h>
#include "config.h"
#include "conversation.h"
#include "logic.h"

// Builds a multipart/form-data body for Whisper and POSTs the WAV clip.
// Returns the transcript, or "" on failure.
String cloudSpeechToText(const String& groqKey, const uint8_t* wav, size_t wavLen) {
  const String boundary = "----mimoBoundary7MA4YWxk";
  String head = "--" + boundary + "\r\n"
                "Content-Disposition: form-data; name=\"file\"; filename=\"speech.wav\"\r\n"
                "Content-Type: audio/wav\r\n\r\n";
  String tail = "\r\n--" + boundary + "\r\n"
                "Content-Disposition: form-data; name=\"model\"\r\n\r\n" + STT_MODEL +
                "\r\n--" + boundary + "\r\n"
                "Content-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n"
                "--" + boundary + "--\r\n";

  size_t total = head.length() + wavLen + tail.length();
  uint8_t* body = (uint8_t*)ps_malloc(total);  // use PSRAM for the big buffer
  if (!body) return "";
  memcpy(body, head.c_str(), head.length());
  memcpy(body + head.length(), wav, wavLen);
  memcpy(body + head.length() + wavLen, tail.c_str(), tail.length());

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  String result;
  if (http.begin(client, String(GROQ_BASE) + "/audio/transcriptions")) {
    http.addHeader("Authorization", "Bearer " + groqKey);
    http.addHeader("Content-Type", "multipart/form-data; boundary=" + boundary);
    int code = http.POST(body, total);
    if (code == 200) {
      JsonDocument doc;
      if (deserializeJson(doc, http.getString()) == DeserializationError::Ok) {
        result = doc["text"].as<String>();
      }
    } else {
      Serial.printf("EV ERROR speech-to-text: Groq HTTP %d\n", code);
    }
    http.end();
  }
  free(body);
  result.trim();
  return result;
}

// Sends the conversation to the LLM and parses {"reply": "...", "emotion": "..."}.
bool cloudThink(const String& groqKey, const String& userText, Reply& out) {
  JsonDocument req;
  req["model"] = LLM_MODEL;
  req["temperature"] = 0.7;
  req["response_format"]["type"] = "json_object";
  JsonArray msgs = req["messages"].to<JsonArray>();

  JsonObject sys = msgs.add<JsonObject>();
  sys["role"] = "system";
  sys["content"] =
      "You are MIMO, a friendly small desk companion. Reply in the same language the user spoke "
      "(English, Tamil, Telugu or Malayalam). Keep replies to one or two short sentences. "
      "Respond ONLY with JSON: {\"reply\": \"<what you say>\", \"emotion\": \"<one of: "
      "neutral|happy|sad|surprised|thinking|sleepy>\", \"command\": \"<empty, or exactly one of: "
      "timer SECONDS | focus MINUTES | remind HH:MM TEXT | alarm HH:MM | mood NAME>\"}. "
      "Use a command only when the user asks you to set a timer, focus session, reminder, alarm or mood.";
  for (const auto& turn : conversationTurns()) {
    JsonObject m = msgs.add<JsonObject>();
    m["role"] = turn.role;
    m["content"] = turn.content;
  }
  JsonObject user = msgs.add<JsonObject>();
  user["role"] = "user";
  user["content"] = userText;

  String payload;
  serializeJson(req, payload);

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  if (!http.begin(client, String(GROQ_BASE) + "/chat/completions")) return false;
  http.addHeader("Authorization", "Bearer " + groqKey);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(payload);
  if (code != 200) {
    Serial.printf("EV ERROR brain: Groq HTTP %d\n", code);
    http.end();
    return false;
  }
  JsonDocument resp;
  DeserializationError err = deserializeJson(resp, http.getString());
  http.end();
  if (err) return false;

  return parseReplyJson(resp["choices"][0]["message"]["content"].as<String>(), out);
}

// ---- streamed speech (Gemini, the server-sent-events endpoint) ----
// The server sends the body in HTTP chunks ("hex size", data, CRLF). A line of the SSE stream can
// span chunks, so the reader below removes the chunk framing before the lines are read.
struct BodyReader {
  WiFiClient* s;
  bool chunked;
  size_t chunkLeft;
  bool done;
};

// One byte with a timeout, or -1 at the end or on timeout.
static int readByteTimeout(WiFiClient* s, uint32_t timeoutMs) {
  uint32_t t0 = millis();
  while (!s->available()) {
    if (!s->connected() || millis() - t0 > timeoutMs) return -1;
    delay(1);
  }
  return s->read();
}

// One line of raw bytes (without the newline), up to a limit.
static String readRawLine(WiFiClient* s, uint32_t timeoutMs) {
  String out;
  for (;;) {
    int c = readByteTimeout(s, timeoutMs);
    if (c < 0 || c == '\n') break;
    if (c != '\r' && out.length() < 20000) out += (char)c;
  }
  return out;
}

// Next body byte, with the chunk framing removed.
static int bodyByte(BodyReader& b, uint32_t timeoutMs) {
  if (b.done) return -1;
  if (!b.chunked) {
    int c = readByteTimeout(b.s, timeoutMs);
    if (c < 0) b.done = true;
    return c;
  }
  if (b.chunkLeft == 0) {
    String hex = readRawLine(b.s, timeoutMs);
    b.chunkLeft = strtoul(hex.c_str(), nullptr, 16);
    if (b.chunkLeft == 0) {          // last chunk: the body is finished
      b.done = true;
      return -1;
    }
  }
  int c = readByteTimeout(b.s, timeoutMs);
  if (c < 0) {
    b.done = true;
    return -1;
  }
  if (--b.chunkLeft == 0) readRawLine(b.s, timeoutMs);   // the CRLF after the chunk data
  return c;
}

// The base64 text of an SSE "data:" line that has inlineData.data, or "" for other lines.
static String audioBase64Of(const String& line) {
  if (!line.startsWith("data:")) return "";
  int k = line.indexOf("\"data\": \"");
  int start = (k >= 0) ? k + 9 : -1;
  if (start < 0) {
    k = line.indexOf("\"data\":\"");
    start = (k >= 0) ? k + 8 : -1;
  }
  if (start < 0) return "";
  int end = line.indexOf('"', start);
  if (end < 0) return "";
  return line.substring(start, end);
}

// A decoded piece of audio. The sink takes ownership of pcm; it returns false to stop.
typedef bool (*PcmSink)(int16_t* pcm, size_t samples, void* ctx);

// Streams the speech for text. Each piece of audio goes to sink as it arrives.
// Returns false if the request failed; pieces already sent are still played.
bool cloudSpeakStream(const String& geminiKey, const String& text, PcmSink sink, void* ctx) {
  JsonDocument req;
  req["contents"][0]["parts"][0]["text"] = text;
  req["generationConfig"]["responseModalities"][0] = "AUDIO";
  req["generationConfig"]["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"]["voiceName"] = TTS_VOICE;
  String payload;
  serializeJson(req, payload);

  String url = String("https://generativelanguage.googleapis.com/v1beta/models/") + TTS_MODEL +
               ":streamGenerateContent?alt=sse&key=" + geminiKey;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(15000);
  const char* keys[] = {"Transfer-Encoding"};
  http.collectHeaders(keys, 1);
  if (!http.begin(client, url)) return false;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(payload);
  if (code != 200) {
    Serial.printf("EV ERROR speech: Gemini HTTP %d\n", code);
    http.end();
    return false;
  }

  BodyReader body;
  body.s = http.getStreamPtr();
  body.chunked = http.header("Transfer-Encoding").equalsIgnoreCase("chunked");
  body.chunkLeft = 0;
  body.done = false;

  uint8_t carry[2];
  size_t carryLen = 0;
  bool ok = true;
  bool sawAudio = false;
  uint32_t deadline = millis() + 60000;
  while (millis() < deadline) {
    String line;
    for (;;) {                                  // one SSE line, decoded from the chunks
      int c = bodyByte(body, 15000);
      if (c < 0 || c == '\n') break;
      if (c != '\r' && line.length() < 40000) line += (char)c;
    }
    if (line.length() == 0) {
      if (body.done) break;
      continue;
    }
    String b64 = audioBase64Of(line);
    if (b64.length() == 0) continue;

    size_t maxOut = b64.length() / 4 * 3 + 3;
    uint8_t* raw = (uint8_t*)ps_malloc(maxOut + carryLen);
    if (!raw) { ok = false; break; }
    memcpy(raw, carry, carryLen);
    size_t decoded = 0;
    if (mbedtls_base64_decode(raw + carryLen, maxOut, &decoded,
                              (const unsigned char*)b64.c_str(), b64.length()) != 0) {
      free(raw);
      ok = false;
      break;
    }
    size_t total = carryLen + decoded;
    size_t usable = total - (total % 2);          // 16-bit samples: an odd byte waits for the next piece
    carryLen = total - usable;
    memcpy(carry, raw + usable, carryLen);
    if (usable >= 2) {
      int16_t* pcm = (int16_t*)ps_malloc(usable);
      if (!pcm) { free(raw); ok = false; break; }
      memcpy(pcm, raw, usable);
      free(raw);
      sawAudio = true;
      if (!sink(pcm, usable / 2, ctx)) break;     // the sink frees pcm if it refuses it
    } else {
      free(raw);
    }
  }
  if (!sawAudio) Serial.println("EV ERROR speech: Gemini sent no audio");
  http.end();
  return ok;
}
