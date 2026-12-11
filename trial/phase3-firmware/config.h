#pragma once

// ---- firmware identity (bump on every release) ----
#define FW_VERSION "3.0.0"

// ---- OTA: URL of a JSON manifest like {"version":"3.0.1","url":"https://.../mimo.bin"} ----
constexpr const char* OTA_MANIFEST_URL = "";

// ---- pins (ESP32-S3; verify against your board before wiring) ----
constexpr int PIN_OLED_SDA = 8;
constexpr int PIN_OLED_SCL = 9;
constexpr int PIN_VOL_UP = 10;       // LOW = pressed
constexpr int PIN_VOL_DOWN = 11;     // LOW = pressed
constexpr int PIN_MIC_WS = 5;        // INMP441
constexpr int PIN_MIC_SCK = 6;
constexpr int PIN_MIC_SD = 7;
constexpr int PIN_SPK_BCLK = 15;     // MAX98357A
constexpr int PIN_SPK_LRC = 16;
constexpr int PIN_SPK_DIN = 17;

// ---- audio ----
constexpr int MIC_RATE = 16000;      // Whisper input
constexpr int TTS_RATE = 24000;      // Gemini TTS output and offline clips
// Robotic voice for speech only: ring modulation with a sine, then coarse levels.
constexpr bool ROBOT_VOICE_ON = true;
constexpr int ROBOT_CARRIER_HZ = 50;
constexpr int ROBOT_STEP = 512;       // levels are rounded to multiples of this (of 32768)
constexpr int MAX_RECORD_SECONDS = 10;
constexpr int VOLUME_MAX = 10;
constexpr int VOLUME_DEFAULT = 6;

// ---- conversation ----
constexpr unsigned long RESET_AFTER_MS = 180000UL;  // 3 minutes idle
constexpr int MAX_HISTORY = 6;

// ---- setup ----
constexpr const char* AP_SSID = "MIMO-Setup";       // password is per device, see provisioning.h
constexpr unsigned long SETUP_HOLD_MS = 5000;       // hold both volume buttons at boot
constexpr unsigned long WIFI_TIMEOUT_MS = 20000;

// ---- time ----
constexpr const char* TZ_STRING = "IST-5:30";       // POSIX TZ, India
constexpr const char* NTP_SERVER = "pool.ntp.org";

// ---- cloud ----
constexpr const char* GROQ_BASE = "https://api.groq.com/openai/v1";
constexpr const char* STT_MODEL = "whisper-large-v3-turbo";
constexpr const char* LLM_MODEL = "openai/gpt-oss-20b";
constexpr const char* TTS_MODEL = "gemini-3.1-flash-tts-preview";   // streams audio (first sound ~1.5 s)
constexpr const char* TTS_VOICE = "Kore";

// ---- focus timer, alarm, alerts (defaults; the user can change them over serial or web) ----
constexpr int FOCUS_DEFAULT_MIN = 15;
constexpr unsigned long ALARM_DURATION_MS = 15000UL;
constexpr unsigned long REMINDER_SHOW_MS = 8000UL;
constexpr unsigned long ALERT_FLASH_PERIOD_MS = 300UL;

// ---- voice activity and wake word ----
constexpr uint32_t VAD_SPEECH_RMS = 1200;    // loud enough to count as speech (16-bit, mic level)
constexpr uint32_t VAD_SILENCE_RMS = 500;    // quieter than this counts as silence
constexpr uint32_t VAD_START_MS = 200;       // this long of speech starts a capture
constexpr uint32_t VAD_END_MS = 700;         // this long of silence ends it
constexpr uint32_t LISTEN_MAX_MS = 6000;     // longest wake-word utterance sent to speech-to-text
constexpr uint32_t COMMAND_WAIT_MS = 8000;   // after "MIMO", wait this long for the command
constexpr uint32_t WAKE_SILENCE_PEAK = 300;  // a recording this quiet is not sent to speech-to-text
constexpr int PREROLL_SAMPLES = 4800;        // 300 ms kept before speech starts

// ---- eyes ----
constexpr unsigned long EYES_FRAME_MS = 40UL;       // 25 fps
constexpr unsigned long BLINK_MS = 180UL;
