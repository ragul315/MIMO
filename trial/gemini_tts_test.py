"""Test Gemini TTS (AI Studio key) for English, Tamil, Telugu and Malayalam.

Reads GOOGLE_TTS_API_KEY from trial/.env. Writes WAV files to trial/samples_gemini/.
"""

import base64
import os
import sys
import wave
from pathlib import Path

import requests
from dotenv import load_dotenv

load_dotenv(Path(__file__).parent / ".env")

MODEL = "gemini-2.5-flash-preview-tts"
API_URL = f"https://generativelanguage.googleapis.com/v1beta/models/{MODEL}:generateContent"
VOICE = "Kore"

SAMPLES = {
    "english": "Hello, I am MIMO. How are you today?",
    "tamil": "வணக்கம், நான் மிமோ. இன்று நீங்கள் எப்படி இருக்கிறீர்கள்?",
    "telugu": "నమస్కారం, నేను మిమో. ఈ రోజు మీరు ఎలా ఉన్నారు?",
    "malayalam": "നമസ്കാരം, ഞാൻ മിമോ. ഇന്ന് സുഖമാണോ?",
}


def synthesize(api_key: str, text: str) -> bytes:
    body = {
        "contents": [{"parts": [{"text": text}]}],
        "generationConfig": {
            "responseModalities": ["AUDIO"],
            "speechConfig": {"voiceConfig": {"prebuiltVoiceConfig": {"voiceName": VOICE}}},
        },
    }
    response = requests.post(API_URL, params={"key": api_key}, json=body, timeout=60)
    if response.status_code != 200:
        raise RuntimeError(f"Gemini TTS error {response.status_code}: {response.text[:300]}")
    part = response.json()["candidates"][0]["content"]["parts"][0]
    return base64.b64decode(part["inlineData"]["data"])  # raw 16-bit PCM, 24 kHz, mono


def save_wav(path: Path, pcm: bytes) -> None:
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(24000)
        wav.writeframes(pcm)


def main() -> int:
    api_key = os.environ.get("GOOGLE_TTS_API_KEY")
    if not api_key:
        print("GOOGLE_TTS_API_KEY is not set in trial/.env")
        return 1

    out_dir = Path(__file__).parent / "samples_gemini"
    out_dir.mkdir(exist_ok=True)

    failures = 0
    for name, text in SAMPLES.items():
        try:
            pcm = synthesize(api_key, text)
        except (RuntimeError, KeyError, IndexError) as err:
            print(f"[{name}] failed: {err}")
            failures += 1
            continue
        path = out_dir / f"{name}.wav"
        save_wav(path, pcm)
        print(f"[{name}] saved {path}")

    if failures:
        print(f"{failures} of {len(SAMPLES)} languages failed.")
        return 1
    print("Done. Play the WAV files in samples_gemini.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
