"""Generates the offline "no internet" clips with Gemini TTS, as WAV files for upload_clips.py.

Needs GEMINI_API_KEY in trial/.env (a key from aistudio.google.com/apikey).
Output: phase3-firmware/clips/<name>.wav (16-bit mono, 24000 Hz). Then upload with upload_clips.py.

Usage:
    python gen_offline_clips.py
"""

import base64
import os
import struct
import sys

import requests
from dotenv import load_dotenv

HERE = os.path.dirname(os.path.abspath(__file__))
load_dotenv(os.path.join(HERE, "..", "..", ".env"))   # trial/.env
OUT_DIR = os.path.join(HERE, "..", "clips")
MODEL = "gemini-2.5-flash-preview-tts"
URL = f"https://generativelanguage.googleapis.com/v1beta/models/{MODEL}:generateContent"
RATE = 24000

CLIPS = {
    "offline_en": "I can't reach the internet right now. Please try again later.",
    "offline_ta": "இப்போது இணையத்தை அடைய முடியவில்லை. பிறகு முயற்சிக்கவும்.",
    "offline_te": "ఇప్పుడు ఇంటర్నెట్‌కి కనెక్ట్ కాలేకపోతున్నాను. తర్వాత మళ్లీ ప్రయత్నించండి.",
    "offline_ml": "ഇപ്പോൾ ഇന്റർനെറ്റ് കിട്ടുന്നില്ല. പിന്നീട് വീണ്ടും ശ്രമിക്കൂ.",
}


def synthesize(key, text):
    body = {
        "contents": [{"parts": [{"text": text}]}],
        "generationConfig": {
            "responseModalities": ["AUDIO"],
            "speechConfig": {"voiceConfig": {"prebuiltVoiceConfig": {"voiceName": "Kore"}}},
        },
    }
    r = requests.post(URL, params={"key": key}, json=body, timeout=60)
    if r.status_code != 200:
        raise RuntimeError(f"Gemini error {r.status_code}: {r.text[:200]}")
    part = r.json()["candidates"][0]["content"]["parts"][0]
    return base64.b64decode(part["inlineData"]["data"])   # raw 16-bit mono PCM at 24 kHz


def wav_bytes(pcm):
    """Wraps raw PCM in the standard 44-byte header that the device expects."""
    n = len(pcm)
    header = b"RIFF" + struct.pack("<I", 36 + n) + b"WAVE"
    header += b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16)
    header += b"data" + struct.pack("<I", n)
    return header + pcm


def main():
    key = os.environ.get("GEMINI_API_KEY")
    if not key:
        print("GEMINI_API_KEY is not set in trial/.env (a key from aistudio.google.com/apikey).")
        return 1
    os.makedirs(OUT_DIR, exist_ok=True)
    for name, text in CLIPS.items():
        try:
            pcm = synthesize(key, text)
        except RuntimeError as err:
            print(f"[{name}] failed: {err}")
            return 1
        path = os.path.join(OUT_DIR, name + ".wav")
        with open(path, "wb") as f:
            f.write(wav_bytes(pcm))
        print(f"[{name}] {len(pcm) // 2} samples -> {os.path.normpath(path)}")
    print("Upload with: python upload_clips.py --http <device-ip> --token <token> clips/*.wav")
    return 0


if __name__ == "__main__":
    sys.exit(main())
