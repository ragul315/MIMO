#pragma once
// Web endpoints on the device. Every route that changes something needs ?token=<device token>,
// which is printed on the serial console at boot.
//   GET  /status                    JSON state (no token needed)
//   GET  /cmd?c=<command>           any serial command, e.g. c=focus%2025
//   GET  /alert?text=...            same as the serial command "a TEXT" (used by break_monitor.py)
//   GET  /clearAlert                same as "k"
//   POST /clip?name=NAME            upload a WAV clip to /clips/NAME.wav (16-bit mono 24 kHz)

#include <LittleFS.h>
#include <WebServer.h>
#include "store.h"

extern WebServer server;
extern Store store;
String mimoRunLine(const char* line);       // defined in mimo.ino
String mimoStatusJson();                    // defined in mimo.ino

inline bool webTokenOk() {
  return server.hasArg("token") && server.arg("token") == String(store.deviceToken);
}

inline void webSendDenied() { server.send(403, "text/plain", "missing or wrong token"); }

static bool gClipOk = false;
static File gClipFile;
static char gClipPath[48] = "";

// Upload handler for POST /clip. Writes the body straight to flash, in pieces.
inline void webClipUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    gClipOk = false;
    gClipPath[0] = '\0';
    if (!webTokenOk() || !server.hasArg("name")) return;
    String name = server.arg("name");
    if (name.length() == 0 || name.length() > 24) return;
    for (size_t i = 0; i < name.length(); i++) {
      char c = name[i];
      bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
      if (!ok) return;
    }
    snprintf(gClipPath, sizeof(gClipPath), "/clips/%s.wav", name.c_str());
    gClipFile = LittleFS.open(gClipPath, "w");
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (gClipFile) gClipFile.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    if (gClipFile) gClipFile.close();
    gClipOk = (gClipPath[0] != '\0');
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (gClipFile) gClipFile.close();
    if (gClipPath[0]) LittleFS.remove(gClipPath);
    gClipOk = false;
  }
}

inline void webRoutes() {
  server.on("/", HTTP_GET, []() {
    server.send(200, "text/plain", "MIMO " FW_VERSION ". GET /status, GET /cmd?c=help&token=...");
  });
  server.on("/status", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", mimoStatusJson());
  });
  server.on("/cmd", HTTP_GET, []() {
    if (!webTokenOk()) return webSendDenied();
    server.send(200, "text/plain", mimoRunLine(server.arg("c").c_str()));
  });
  server.on("/alert", HTTP_GET, []() {
    if (!webTokenOk()) return webSendDenied();
    String line = "a " + server.arg("text");
    server.send(200, "text/plain", mimoRunLine(line.c_str()));
  });
  server.on("/clearAlert", HTTP_GET, []() {
    if (!webTokenOk()) return webSendDenied();
    server.send(200, "text/plain", mimoRunLine("k"));
  });
  server.on("/clip", HTTP_POST,
            []() {
              if (gClipOk) server.send(200, "text/plain", "saved");
              else server.send(400, "text/plain", "upload refused (token, name or storage)");
            },
            webClipUpload);
  server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
  server.begin();
}
