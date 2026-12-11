#pragma once
// OTA updates. On boot, MIMO fetches a small JSON manifest, and if it lists a newer version,
// downloads the firmware and reboots into it. The ESP32 bootloader keeps the old firmware in
// the other app slot, so a bad image can be rolled back.
// NOT TESTED ON HARDWARE YET.

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include "config.h"

// Call once after a successful Wi-Fi connection on boot, so the running image is kept.
void otaMarkRunningImageValid() {
  esp_ota_mark_app_valid_cancel_rollback();
}

// Checks the manifest and updates if a different version is published.
// Returns true if an update was started (the device then reboots).
bool otaCheckAndUpdate() {
  if (strlen(OTA_MANIFEST_URL) == 0) return false;

  WiFiClientSecure client;
  client.setInsecure();  // see TLS note in cloud.h

  HTTPClient http;
  if (!http.begin(client, OTA_MANIFEST_URL)) return false;
  if (http.GET() != 200) {
    http.end();
    return false;
  }
  JsonDocument manifest;
  bool parsed = deserializeJson(manifest, http.getString()) == DeserializationError::Ok;
  http.end();
  if (!parsed) return false;

  String latest = manifest["version"].as<String>();
  String url = manifest["url"].as<String>();
  if (latest.length() == 0 || url.length() == 0 || latest == FW_VERSION) return false;

  Serial.printf("OTA: %s -> %s\n", FW_VERSION, latest.c_str());
  t_httpUpdate_return result = httpUpdate.update(client, url);
  if (result == HTTP_UPDATE_OK) {
    return true;  // the library reboots on success
  }
  Serial.printf("OTA failed: %s\n", httpUpdate.getLastErrorString().c_str());
  return false;
}
