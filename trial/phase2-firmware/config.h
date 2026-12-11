#pragma once

// ---- firmware identity (bump on every release) ----
#define FW_VERSION "1.0.0"

// ---- OTA: URL of a JSON manifest like {"version":"1.0.1","url":"https://.../mimo.bin"} ----
// Leave empty to disable OTA checks.
constexpr const char* OTA_MANIFEST_URL = "";

// ---- pins (chosen for ESP32-S3; verify against your board before wiring) ----
constexpr int PIN_OLED_SDA = 8;
constexpr int PIN_OLED_SCL = 9;
constexpr int PIN_VOL_UP = 10;       // volume up button; LOW = pressed
constexpr int PIN_VOL_DOWN = 11;     // volume down button; LOW = pressed
// Talk = hold both volume buttons together. Setup = hold both at boot for SETUP_HOLD_MS.
constexpr int PIN_MIC_WS = 5;        // INMP441 word select
constexpr int PIN_MIC_SCK = 6;       // INMP441 bit clock
constexpr int PIN_MIC_SD = 7;        // INMP441 data
constexpr int PIN_SPK_BCLK = 15;     // MAX98357A bit clock
constexpr int PIN_SPK_LRC = 16;      // MAX98357A word select
constexpr int PIN_SPK_DIN = 17;      // MAX98357A data

// ---- audio ----
constexpr int MIC_RATE = 16000;      // Whisper input
constexpr int TTS_RATE = 24000;      // Gemini TTS output
constexpr int MAX_RECORD_SECONDS = 10;
constexpr int VOLUME_MAX = 10;       // volume steps 0..10
constexpr int VOLUME_DEFAULT = 6;

// ---- conversation ----
constexpr unsigned long RESET_AFTER_MS = 180000UL;  // 3 minutes idle
constexpr int MAX_HISTORY = 6;                      // last 3 exchanges

// ---- setup ----
constexpr const char* AP_SSID = "MIMO-Setup";       // password is per device, see provisioning.h
constexpr unsigned long SETUP_HOLD_MS = 5000;       // hold button at boot to re-run setup
constexpr unsigned long WIFI_TIMEOUT_MS = 20000;

// ---- cloud endpoints ----
constexpr const char* GROQ_BASE = "https://api.groq.com/openai/v1";
constexpr const char* STT_MODEL = "whisper-large-v3-turbo";
constexpr const char* LLM_MODEL = "openai/gpt-oss-20b";
constexpr const char* TTS_MODEL = "gemini-2.5-flash-preview-tts";
constexpr const char* TTS_VOICE = "Kore";
