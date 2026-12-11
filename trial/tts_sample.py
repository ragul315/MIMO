"""Generate sample speech in English, Tamil, Telugu and Malayalam using Google Cloud TTS.

Usage (PowerShell):
    $env:GOOGLE_TTS_API_KEY = "your-key-here"
    python tts_sample.py

Writes one MP3 per language into the samples/ folder next to this file.
"""

import base64
import os
import sys
from pathlib import Path

import requests
from dotenv import load_dotenv

load_dotenv(Path(__file__).parent / ".env")


API_URL = "https://texttospeech.googleapis.com/v1/text:synthesize"

SAMPLES = {
    "english": ("en-IN", "en-IN-Standard-A", "Hello, I am MIMO. How are you today?"),
    "tamil": ("ta-IN", "ta-IN-Standard-A", "வணக்கம், நான் மிமோ. இன்று நீங்கள் எப்படி இருக்கிறீர்கள்?"),
    "telugu": ("te-IN", "te-IN-Standard-A", "నమస్కారం, నేను మిమో. ఈ రోజు మీరు ఎలా ఉన్నారు?"),
    "malayalam": ("ml-IN", "ml-IN-Standard-A", "നമസ്കാരം, ഞാൻ മിമോ. ഇന്ന് സുഖമാണോ?"),
}


def synthesize(api_key: str, language_code: str, voice_name: str, text: str) -> bytes:
    body = {
        "input": {"text": text},
        "voice": {"languageCode": language_code, "name": voice_name},
        "audioConfig": {"audioEncoding": "MP3"},
    }
    response = requests.post(API_URL, params={"key": api_key}, json=body, timeout=30)
    if response.status_code != 200:
        raise RuntimeError(f"Google TTS error {response.status_code}: {response.text[:300]}")
    return base64.b64decode(response.json()["audioContent"])


def main() -> int:
    api_key = os.environ.get("GOOGLE_TTS_API_KEY")
    if not api_key:
        print("GOOGLE_TTS_API_KEY is not set. Set it in this terminal first.")
        return 1

    out_dir = Path(__file__).parent / "samples"
    out_dir.mkdir(exist_ok=True)

    failures = 0
    for name, (lang, voice, text) in SAMPLES.items():
        try:
            audio = synthesize(api_key, lang, voice, text)
        except RuntimeError as err:
            print(f"[{name}] failed: {err}")
            failures += 1
            continue
        path = out_dir / f"{name}.mp3"
        path.write_bytes(audio)
        print(f"[{name}] saved {path}")

    if failures:
        print(f"{failures} of {len(SAMPLES)} languages failed.")
        return 1
    print("Done. Open the samples folder and play each MP3.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
