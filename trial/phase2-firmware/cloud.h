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
      Serial.printf("STT error %d\n", code);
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
      "neutral|happy|sad|surprised|thinking|sleepy>\"}";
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
    Serial.printf("LLM error %d\n", code);
    http.end();
    return false;
  }
  JsonDocument resp;
  DeserializationError err = deserializeJson(resp, http.getString());
  http.end();
  if (err) return false;

  return parseReplyJson(resp["choices"][0]["message"]["content"].as<String>(), out);
}

// Gemini TTS. Returns PCM (16-bit mono, TTS_RATE) in a PSRAM buffer the caller must free(),
// or nullptr on failure.
int16_t* cloudTextToSpeech(const String& geminiKey, const String& text, size_t& samplesOut) {
  samplesOut = 0;
  JsonDocument req;
  req["contents"][0]["parts"][0]["text"] = text;
  req["generationConfig"]["responseModalities"][0] = "AUDIO";
  req["generationConfig"]["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"]["voiceName"] = TTS_VOICE;
  String payload;
  serializeJson(req, payload);

  String url = String("https://generativelanguage.googleapis.com/v1beta/models/") + TTS_MODEL +
               ":generateContent?key=" + geminiKey;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  if (!http.begin(client, url)) return nullptr;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(payload);
  if (code != 200) {
    Serial.printf("TTS error %d\n", code);
    http.end();
    return nullptr;
  }
  // The audio arrives as a base64 string inside a large JSON response. Pull it out directly
  // to avoid parsing hundreds of KB with the JSON library.
  String body = http.getString();
  http.end();
  int start = body.indexOf("\"data\": \"");
  if (start < 0) start = body.indexOf("\"data\":\"");
  if (start < 0) return nullptr;
  start = body.indexOf('"', start + 7) + 1;
  int end = body.indexOf('"', start);
  if (end < 0) return nullptr;

  size_t b64Len = end - start;
  size_t outLen = (b64Len / 4) * 3;
  uint8_t* pcm = (uint8_t*)ps_malloc(outLen);
  if (!pcm) return nullptr;
  size_t written = 0;
  if (mbedtls_base64_decode(pcm, outLen, &written, (const unsigned char*)body.c_str() + start, b64Len) != 0) {
    free(pcm);
    return nullptr;
  }
  samplesOut = written / 2;
  return (int16_t*)pcm;
}
