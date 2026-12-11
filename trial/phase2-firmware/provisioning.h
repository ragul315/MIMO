#pragma once
// First-time setup: MIMO starts an access point and serves a form.
// The phone connects to "MIMO-Setup", opens http://192.168.4.1, and enters Wi-Fi and API keys.
// Values are stored in NVS (flash), so they survive reboots and OTA updates.
//
// The setup AP password is unique per board (see deviceSetupPassword()).

#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include "config.h"

#if __has_include("secrets.h")
#include "secrets.h"  // generated from trial/.env by tools/make_secrets.py
#define HAVE_SECRETS 1
#endif

// Per-board setup password, derived from the chip's MAC so every board differs.
// Print this on the device label: "mimo-" + last 4 hex digits of the MAC.
String deviceSetupPassword() {
  uint64_t mac = ESP.getEfuseMac();
  char buf[16];
  snprintf(buf, sizeof(buf), "mimo-%04X", (unsigned)(mac & 0xFFFF));
  return String(buf);
}

struct Settings {
  String ssid;
  String wifiPass;
  String groqKey;
  String geminiKey;
  bool complete() const { return ssid.length() && groqKey.length() && geminiKey.length(); }
};

Settings loadSettings() {
  Preferences prefs;
  prefs.begin("mimo", true);  // read-only
  Settings s;
  s.ssid = prefs.getString("ssid", "");
  s.wifiPass = prefs.getString("wifi_pass", "");
  s.groqKey = prefs.getString("groq", "");
  s.geminiKey = prefs.getString("gemini", "");
  prefs.end();
#ifdef HAVE_SECRETS
  // Fall back to the keys from trial/.env when nothing has been saved yet.
  if (s.groqKey.length() == 0) s.groqKey = DEFAULT_GROQ_KEY;
  if (s.geminiKey.length() == 0) s.geminiKey = DEFAULT_GEMINI_KEY;
#endif
  return s;
}

void saveSettings(const Settings& s) {
  Preferences prefs;
  prefs.begin("mimo", false);
  prefs.putString("ssid", s.ssid);
  prefs.putString("wifi_pass", s.wifiPass);
  prefs.putString("groq", s.groqKey);
  prefs.putString("gemini", s.geminiKey);
  prefs.end();
}

static const char SETUP_PAGE[] PROGMEM = R"HTML(
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>MIMO setup</title></head><body style="font-family:sans-serif;max-width:420px;margin:24px auto;padding:0 16px">
<h2>MIMO setup</h2>
<form method="POST" action="/save">
<label>Wi-Fi name<br><input name="ssid" required style="width:100%"></label><br><br>
<label>Wi-Fi password<br><input name="wifi_pass" type="password" style="width:100%"></label><br><br>
<label>Groq API key<br><input name="groq" required style="width:100%"></label><br><br>
<label>Gemini API key<br><input name="gemini" required style="width:100%"></label><br><br>
<button type="submit" style="padding:8px 16px">Save and restart</button>
</form></body></html>
)HTML";

// Runs forever until the form is saved, then restarts the device.
[[noreturn]] void runSetupPortal() {
  WiFi.mode(WIFI_AP);
  String apPass = deviceSetupPassword();
  WiFi.softAP(AP_SSID, apPass.c_str());
  Serial.printf("Setup password: %s\n", apPass.c_str());
  Serial.printf("Setup mode. Connect to '%s' and open http://%s\n", AP_SSID,
                WiFi.softAPIP().toString().c_str());

  WebServer server(80);
  server.on("/", HTTP_GET, [&server]() { server.send(200, "text/html", SETUP_PAGE); });
  server.on("/save", HTTP_POST, [&server]() {
    Settings s;
    s.ssid = server.arg("ssid");
    s.wifiPass = server.arg("wifi_pass");
    s.groqKey = server.arg("groq");
    s.geminiKey = server.arg("gemini");
    if (!s.complete()) {
      server.send(400, "text/plain", "Wi-Fi name and both API keys are required.");
      return;
    }
    saveSettings(s);
    server.send(200, "text/plain", "Saved. MIMO is restarting.");
    delay(1000);
    ESP.restart();
  });
  server.begin();
  while (true) {
    server.handleClient();
    delay(5);
  }
}

// Returns true when connected to the saved Wi-Fi network.
bool connectWifi(const Settings& s) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(s.ssid.c_str(), s.wifiPass.c_str());
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_TIMEOUT_MS) {
    delay(200);
  }
  return WiFi.status() == WL_CONNECTED;
}
