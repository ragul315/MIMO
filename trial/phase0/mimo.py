"""MIMO Phase 0: PC voice loop with a simple animated face.

Hold SPACE to talk, release to send.
  Mic -> Groq Whisper (speech to text)
      -> Groq gpt-oss-20b (reply + emotion, JSON)
      -> Gemini TTS (speech)
      -> speakers, while the face shows the emotion.

Keys are read from trial/.env:
  GROQ_API_KEY=...
  GEMINI_API_KEY=...   (free key from https://aistudio.google.com/apikey)
"""

import base64
import io
import json
import os
import threading
import time
import wave
from pathlib import Path

import numpy as np
import pygame
import requests
import sounddevice as sd
from dotenv import load_dotenv

load_dotenv(Path(__file__).resolve().parent.parent / ".env")

GROQ_KEY = os.environ.get("GROQ_API_KEY")
GEMINI_KEY = os.environ.get("GEMINI_API_KEY")

GROQ_URL = "https://api.groq.com/openai/v1"
STT_MODEL = "whisper-large-v3-turbo"
LLM_MODEL = "openai/gpt-oss-20b"
TTS_MODEL = "gemini-2.5-flash-preview-tts"
TTS_VOICE = "Kore"
TTS_URL = f"https://generativelanguage.googleapis.com/v1beta/models/{TTS_MODEL}:generateContent"

MIC_RATE = 16000   # Whisper wants 16 kHz mono
TTS_RATE = 24000   # Gemini TTS returns 24 kHz 16-bit mono PCM

EMOTIONS = ["neutral", "happy", "sad", "surprised", "thinking", "sleepy"]

RESET_AFTER_SECONDS = 180   # forget the conversation after 3 minutes idle
MAX_HISTORY_MESSAGES = 10   # last 5 exchanges
history: list[dict] = []
last_turn_at = 0.0

SYSTEM_PROMPT = (
    "You are MIMO, a friendly small desk companion. Reply in the same language the "
    "user spoke (English, Tamil, Telugu or Malayalam). Keep replies to one or two "
    "short sentences. Respond ONLY with JSON in this form: "
    '{"reply": "<what you say out loud>", "emotion": "<one of: '
    + "|".join(EMOTIONS)
    + '>"}'
)

# ---------- AI calls ----------


def speech_to_text(wav_bytes: bytes) -> str:
    response = requests.post(
        f"{GROQ_URL}/audio/transcriptions",
        headers={"Authorization": f"Bearer {GROQ_KEY}"},
        files={"file": ("speech.wav", wav_bytes, "audio/wav")},
        data={"model": STT_MODEL, "response_format": "json", "temperature": 0},
        timeout=60,
    )
    response.raise_for_status()
    return response.json()["text"].strip()


def think(user_text: str) -> tuple[str, str]:
    global last_turn_at
    # Conversation reset: forget the chat after 3 minutes of silence.
    if time.time() - last_turn_at > RESET_AFTER_SECONDS:
        history.clear()

    response = requests.post(
        f"{GROQ_URL}/chat/completions",
        headers={"Authorization": f"Bearer {GROQ_KEY}"},
        json={
            "model": LLM_MODEL,
            "messages": [{"role": "system", "content": SYSTEM_PROMPT}, *history,
                         {"role": "user", "content": user_text}],
            "response_format": {"type": "json_object"},
            "temperature": 0.7,
        },
        timeout=60,
    )
    response.raise_for_status()
    data = json.loads(response.json()["choices"][0]["message"]["content"])
    emotion = data.get("emotion", "neutral")
    if emotion not in EMOTIONS:
        emotion = "neutral"
    reply = data.get("reply", "").strip()

    history.append({"role": "user", "content": user_text})
    history.append({"role": "assistant", "content": reply})
    del history[:-MAX_HISTORY_MESSAGES]  # keep the history short
    last_turn_at = time.time()
    return reply, emotion


def text_to_speech(text: str) -> np.ndarray:
    response = requests.post(
        TTS_URL,
        params={"key": GEMINI_KEY},
        json={
            "contents": [{"parts": [{"text": text}]}],
            "generationConfig": {
                "responseModalities": ["AUDIO"],
                "speechConfig": {"voiceConfig": {"prebuiltVoiceConfig": {"voiceName": TTS_VOICE}}},
            },
        },
        timeout=60,
    )
    response.raise_for_status()
    part = response.json()["candidates"][0]["content"]["parts"][0]
    return np.frombuffer(base64.b64decode(part["inlineData"]["data"]), dtype=np.int16)


# ---------- audio helpers ----------


def to_wav_bytes(samples: np.ndarray) -> bytes:
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(MIC_RATE)
        wav.writeframes(samples.tobytes())
    return buffer.getvalue()


# ---------- shared state between the face and the worker thread ----------

state = {
    "mood": "neutral",
    "status": "Hold SPACE to talk",
    "busy": False,
}


def run_turn(wav_bytes: bytes) -> None:
    try:
        state["mood"], state["status"] = "thinking", "Listening to you..."
        user_text = speech_to_text(wav_bytes)
        print(f"You:  {user_text or '(nothing heard)'}")
        if not user_text:
            state["mood"], state["status"] = "neutral", "Hold SPACE to talk"
            return

        reply, emotion = think(user_text)
        print(f"MIMO [{emotion}]: {reply}")
        state["mood"], state["status"] = emotion, reply

        pcm = text_to_speech(reply)
        sd.play(pcm, TTS_RATE)
        sd.wait()
    except requests.HTTPError as err:
        print(f"API error: {err.response.status_code} {err.response.text[:300]}")
        state["mood"], state["status"] = "sad", "Something went wrong. Check the console."
        time.sleep(2)
    except Exception as err:  # keep the face running on any failure
        print(f"Error: {err}")
        state["mood"], state["status"] = "sad", "Something went wrong. Check the console."
        time.sleep(2)
    finally:
        state["mood"], state["status"] = "neutral", "Hold SPACE to talk"
        state["busy"] = False


# ---------- face ----------

WIDTH, HEIGHT = 480, 320
BG = (18, 22, 38)
EYE = (0, 220, 255)

# height of each eye, and vertical shift of the pupil ("look")
MOOD_SHAPE = {
    "neutral": {"h": 120, "look": 0},
    "happy": {"h": 70, "look": 0},
    "sad": {"h": 100, "look": 15},
    "surprised": {"h": 160, "look": 0},
    "thinking": {"h": 120, "look": -30},
    "sleepy": {"h": 45, "look": 10},
}


def draw_face(surface, mood: str, blinking: bool, t: float) -> None:
    shape = MOOD_SHAPE.get(mood, MOOD_SHAPE["neutral"])
    height = 8 if blinking else shape["h"]
    bob = int(4 * np.sin(t * 2))  # gentle idle bob
    width = 90
    gap = 60
    cx = WIDTH // 2
    cy = HEIGHT // 2 + bob + shape["look"] // 3

    for x in (cx - gap - width // 2, cx + gap - width // 2):
        rect = pygame.Rect(x, cy - height // 2, width, height)
        pygame.draw.rect(surface, EYE, rect, border_radius=min(40, height // 2))

    if mood == "happy" and not blinking:
        # smile arc under the eyes
        pygame.draw.arc(surface, EYE, pygame.Rect(cx - 50, cy + 60, 100, 50), 3.4, 6.0, 6)


def main() -> None:
    if not GROQ_KEY or not GEMINI_KEY:
        missing = [name for name, val in (("GROQ_API_KEY", GROQ_KEY), ("GEMINI_API_KEY", GEMINI_KEY)) if not val]
        print(f"Missing in trial/.env: {', '.join(missing)}")
        return

    pygame.init()
    screen = pygame.display.set_mode((WIDTH, HEIGHT))
    pygame.display.set_caption("MIMO Phase 0")
    font = pygame.font.SysFont(None, 26)
    clock = pygame.time.Clock()

    frames: list[np.ndarray] = []
    stream = None
    recording = False
    next_blink = time.time() + 3
    blink_until = 0.0
    start = time.time()

    def on_audio(indata, _frames, _time, _status):
        frames.append(indata.copy())

    running = True
    while running:
        for event in pygame.event.get():
            if event.type == pygame.QUIT:
                running = False
            elif event.type == pygame.KEYDOWN and event.key == pygame.K_SPACE:
                if not recording and not state["busy"]:
                    frames.clear()
                    stream = sd.InputStream(samplerate=MIC_RATE, channels=1, dtype="int16", callback=on_audio)
                    stream.start()
                    recording = True
                    state["status"] = "Listening... release SPACE to send"
            elif event.type == pygame.KEYUP and event.key == pygame.K_SPACE and recording:
                stream.stop()
                stream.close()
                recording = False
                samples = np.concatenate(frames) if frames else np.zeros(0, dtype=np.int16)
                if len(samples) < MIC_RATE // 3:  # under ~0.3 s, ignore
                    state["status"] = "Hold SPACE to talk"
                else:
                    state["busy"] = True
                    threading.Thread(target=run_turn, args=(to_wav_bytes(samples),), daemon=True).start()

        now = time.time()
        if now >= next_blink:
            blink_until = now + 0.15
            next_blink = now + np.random.uniform(2.5, 5.0)
        blinking = now < blink_until

        mood = "thinking" if recording else state["mood"]
        screen.fill(BG)
        draw_face(screen, mood, blinking, now - start)
        text = font.render(state["status"][:60], True, (200, 200, 200))
        screen.blit(text, (16, HEIGHT - 32))
        pygame.display.flip()
        clock.tick(30)

    if stream is not None and recording:
        stream.stop()
        stream.close()
    pygame.quit()


if __name__ == "__main__":
    main()
