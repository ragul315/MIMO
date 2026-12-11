"""PC stand-ins for the device's clock, speaker, microphone and cloud.

RealClock / WinAudio / RealCloud  - used by the GUI (mimo_sim.py)
FakeClock / NullAudio / FakeCloud - used by the tests (no time passes, no sound, no network)
"""

import ctypes
import json
import math
import os
import struct
import tempfile
import time

import device_core as dc

HERE = os.path.dirname(os.path.abspath(__file__))
ENV_PATH = os.path.join(HERE, "..", ".env")                     # trial/.env, same keys as the device
CLIP_DIR = os.path.join(HERE, "..", "phase3-firmware", "clips")  # the WAV clips to play


# ---------------- clock ----------------
class RealClock:
    def ms(self):
        return int(time.monotonic() * 1000)

    def minute_and_day(self):
        lt = time.localtime()
        return lt.tm_hour * 60 + lt.tm_min, lt.tm_year * 400 + lt.tm_yday

    def hhmm(self):
        return time.strftime("%H:%M")


class FakeClock:
    def __init__(self, ms=0, minute=8 * 60, day=1):
        self._ms, self.minute, self.day = ms, minute, day

    def ms(self):
        return self._ms

    def advance(self, ms):
        self._ms += ms

    def minute_and_day(self):
        return self.minute, self.day

    def hhmm(self):
        return f"{self.minute // 60:02d}:{self.minute % 60:02d}"


# ---------------- sound ----------------
def wav_bytes(pcm, rate=dc.TTS_RATE):
    n = len(pcm)
    h = b"RIFF" + struct.pack("<I", 36 + n) + b"WAVE"
    h += b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)
    h += b"data" + struct.pack("<I", n)
    return h + pcm


def scale_pcm(pcm, gain):
    out = bytearray(len(pcm))
    for i in range(0, len(pcm) - 1, 2):
        s = struct.unpack_from("<h", pcm, i)[0]
        v = max(-32768, min(32767, int(s * gain)))
        struct.pack_into("<h", out, i, v)
    return bytes(out)


def tone_pcm(kind, ms, gain):
    """Alarm alternates 800/1200 Hz every 300 ms; chime rises through four notes."""
    chime = [523, 659, 784, 1047]
    total = ms * dc.TTS_RATE // 1000
    out = bytearray()
    for n in range(total):
        t = n * 1000 // dc.TTS_RATE
        if kind == "alarm":
            freq = 1200 if (t // 300) % 2 else 800
        elif kind == "listen_start":
            freq = 1000
        elif kind == "listen_end":
            freq = 600
        else:
            freq = chime[(t // 250) % 4]
        v = int(9000 * math.sin(2 * math.pi * freq * n / dc.TTS_RATE))
        out += struct.pack("<h", int(v * gain))
    return bytes(out)


class WinMic:
    """Continuous microphone capture with the Windows waveIn API (built into Windows, no packages).
    Mono 16-bit PCM. The device's own wake-word pipeline reads it chunk by chunk, so the PC
    behaves like the hardware: it listens all the time and only the words after "MIMO" go to the cloud."""

    RATES = (16000, 22050, 44100)   # the first one the PC's microphone accepts is used
    BUFFERS = 4
    BUF_MS = 100
    WHDR_DONE = 0x1
    WAVE_MAPPER = 0xFFFFFFFF

    class WAVEFORMATEX(ctypes.Structure):
        _fields_ = [("wFormatTag", ctypes.c_uint16), ("nChannels", ctypes.c_uint16),
                    ("nSamplesPerSec", ctypes.c_uint32), ("nAvgBytesPerSec", ctypes.c_uint32),
                    ("nBlockAlign", ctypes.c_uint16), ("wBitsPerSample", ctypes.c_uint16),
                    ("cbSize", ctypes.c_uint16)]

    class WAVEHDR(ctypes.Structure):
        _fields_ = [("lpData", ctypes.c_void_p), ("dwBufferLength", ctypes.c_uint32),
                    ("dwBytesRecorded", ctypes.c_uint32), ("dwUser", ctypes.c_void_p),
                    ("dwFlags", ctypes.c_uint32), ("dwLoops", ctypes.c_uint32),
                    ("lpNext", ctypes.c_void_p), ("reserved", ctypes.c_void_p)]

    def __init__(self, log=print):
        self._winmm = ctypes.windll.winmm
        self.log = log
        self.rate = 0
        self.recording = False
        self._hwi = ctypes.c_void_p()
        self._bufs = []

    def _check(self, err, what):
        if err:
            msg = ctypes.create_unicode_buffer(256)
            self._winmm.waveInGetErrorTextW(err, msg, 255)
            raise RuntimeError(f"{what}: {msg.value} (code {err})")

    def start(self):
        last = None
        for rate in self.RATES:
            fmt = self.WAVEFORMATEX(1, 1, rate, rate * 2, 2, 16, 0)
            err = self._winmm.waveInOpen(ctypes.byref(self._hwi), self.WAVE_MAPPER,
                                         ctypes.byref(fmt), 0, 0, 0)
            if err == 0:
                self.rate = rate
                break
            last = f"waveInOpen at {rate} Hz failed (code {err})"
        else:
            raise RuntimeError(last or "no microphone")
        frames = rate * self.BUF_MS // 1000
        size = frames * 2
        self._bufs = []
        for _ in range(self.BUFFERS):
            data = ctypes.create_string_buffer(size)
            hdr = self.WAVEHDR(ctypes.cast(data, ctypes.c_void_p), size, 0, None, 0, 0, None, None)
            self._check(self._winmm.waveInPrepareHeader(self._hwi, ctypes.byref(hdr), ctypes.sizeof(hdr)),
                        "waveInPrepareHeader")
            self._check(self._winmm.waveInAddBuffer(self._hwi, ctypes.byref(hdr), ctypes.sizeof(hdr)),
                        "waveInAddBuffer")
            self._bufs.append((data, hdr))
        self._check(self._winmm.waveInStart(self._hwi), "waveInStart")
        self.recording = True

    def read_chunks(self):
        """Returns the PCM blocks that finished since the last call (bytes each) and re-queues the buffers."""
        out = []
        if not self.recording:
            return out
        for data, hdr in self._bufs:
            if not (hdr.dwFlags & self.WHDR_DONE):
                continue
            n = hdr.dwBytesRecorded
            out.append(ctypes.string_at(data, n))
            hdr.dwBytesRecorded = 0
            self._winmm.waveInAddBuffer(self._hwi, ctypes.byref(hdr), ctypes.sizeof(hdr))
        return out

    def stop(self):
        if not self.recording:
            return
        self.recording = False
        try:
            self._winmm.waveInReset(self._hwi)
            for data, hdr in self._bufs:
                self._winmm.waveInUnprepareHeader(self._hwi, ctypes.byref(hdr), ctypes.sizeof(hdr))
            self._winmm.waveInClose(self._hwi)
        except Exception:
            pass
        self._bufs = []


def hw_rate():
    return 16000


class WinAudio:
    """Plays through the PC speakers with winsound. Each new sound stops the old one.
    The PC microphone is read continuously (WinMic), like the device's mic."""

    def __init__(self, log=print):
        import winsound
        self._ws = winsound
        self.volume = dc.VOLUME_DEFAULT
        self.log = log
        self._tmp = os.path.join(tempfile.gettempdir(), "mimo_sim")
        os.makedirs(self._tmp, exist_ok=True)
        self.mic = WinMic(log=log)
        self._hwo = None
        self._inflight = []
        self._winmm = None
        self._robot_phase = 0

    def set_volume(self, v):
        self.volume = v

    def _gain(self):
        return self.volume / dc.VOLUME_MAX

    def _play_file(self, path):
        self._ws.PlaySound(path, self._ws.SND_FILENAME | self._ws.SND_ASYNC)

    def play_pcm(self, pcm):
        path = os.path.join(self._tmp, "speech.wav")
        with open(path, "wb") as f:
            f.write(wav_bytes(scale_pcm(pcm, self._gain())))
        self._play_file(path)

    def tone(self, kind, ms):
        path = os.path.join(self._tmp, f"{kind}.wav")
        with open(path, "wb") as f:
            f.write(wav_bytes(tone_pcm(kind, ms, self._gain())))
        self._play_file(path)

    def play_clip(self, name):
        path = os.path.join(CLIP_DIR, name + ".wav")
        if not os.path.exists(path):
            self.log(f"EV ERROR clip missing {name} (upload it, or run gen_offline_clips.py)")
            return
        self._play_file(path)

    # ---- streamed speech: waveOut, so each piece plays as soon as it arrives ----
    WAVE_MAPPER = 0xFFFFFFFF
    MAX_INFLIGHT = 8

    def stream_open(self):
        import ctypes
        self._ws.PlaySound(None, 0)                # a sound that is still playing stops
        self._stream_close_handle()
        self._robot_phase = 0
        self._winmm = getattr(self, "_winmm", None) or ctypes.windll.winmm
        self._hwo = ctypes.c_void_p()
        self._inflight = []
        fmt = WinMic.WAVEFORMATEX(1, 1, dc.TTS_RATE, dc.TTS_RATE * 2, 2, 16, 0)
        err = self._winmm.waveOutOpen(ctypes.byref(self._hwo), self.WAVE_MAPPER, ctypes.byref(fmt), 0, 0, 0)
        if err:
            self._hwo = None
            raise RuntimeError(f"waveOutOpen failed (code {err})")

    def stream_write(self, pcm):
        import ctypes
        if dc.ROBOT_VOICE:
            pcm, self._robot_phase = dc.robot_pcm(pcm, self._robot_phase)
        data = scale_pcm(pcm, self._gain())
        buf = ctypes.create_string_buffer(data, len(data))
        hdr = WinMic.WAVEHDR(ctypes.cast(buf, ctypes.c_void_p), len(data), 0, None, 0, 0, None, None)
        while len(self._inflight) >= self.MAX_INFLIGHT:
            self._reap(wait=True)
        self._winmm.waveOutPrepareHeader(self._hwo, ctypes.byref(hdr), ctypes.sizeof(hdr))
        self._winmm.waveOutWrite(self._hwo, ctypes.byref(hdr), ctypes.sizeof(hdr))
        self._inflight.append((buf, hdr))

    def _reap(self, wait=False):
        import ctypes
        while True:
            for item in list(self._inflight):
                buf, hdr = item
                if hdr.dwFlags & WinMic.WHDR_DONE:
                    self._winmm.waveOutUnprepareHeader(self._hwo, ctypes.byref(hdr), ctypes.sizeof(hdr))
                    self._inflight.remove(item)
                    return
            if not wait or not self._inflight:
                return
            time.sleep(0.005)

    def stream_close(self):
        if self._hwo is None:
            return
        while self._inflight:                     # wait until the last piece has played
            self._reap(wait=True)
        self._stream_close_handle()

    def _stream_close_handle(self):
        hwo = getattr(self, "_hwo", None)
        if hwo:
            try:
                self._winmm.waveOutReset(hwo)
                self._winmm.waveOutClose(hwo)
            except Exception:
                pass
        self._hwo = None

    def start_mic(self):
        """Starts the microphone. Returns its sample rate, or 0 if there is no microphone."""
        try:
            self.mic.start()
            self.log(f"DEBUG microphone listening ({self.mic.rate} Hz mono 16-bit)")
            return self.mic.rate
        except RuntimeError as exc:
            self.log(f"EV ERROR microphone unavailable: {exc}")
            return 0

    def read_mic(self):
        """New PCM blocks from the microphone since the last call."""
        return self.mic.read_chunks()


class NullAudio:
    """Test double: records what would have been played."""

    def __init__(self):
        self.volume = dc.VOLUME_DEFAULT
        self.calls = []

    def set_volume(self, v):
        self.volume = v

    def play_pcm(self, pcm):
        self.calls.append(("pcm", len(pcm)))

    def tone(self, kind, ms):
        self.calls.append(("tone", kind, ms))

    def play_clip(self, name):
        self.calls.append(("clip", name))

    def stream_open(self):
        self._stream_bytes = 0

    def stream_write(self, pcm):
        self._stream_bytes += len(pcm)

    def stream_close(self):
        if getattr(self, "_stream_bytes", 0):
            self.calls.append(("pcm", self._stream_bytes))
        self._stream_bytes = 0

    def start_mic(self):
        return 16000

    def read_mic(self):
        return []


# ---------------- cloud ----------------
def load_env():
    values = {}
    if os.path.exists(ENV_PATH):
        with open(ENV_PATH, encoding="utf-8") as f:
            for line in f:
                if "=" in line and not line.lstrip().startswith("#"):
                    k, v = line.split("=", 1)
                    values[k.strip()] = v.strip()
    return values


def sse_audio(lines):
    """Yields 16-bit PCM pieces from Gemini's streamed SSE lines. Each audio part is base64 on its
    own, and a part can end on an odd byte: that byte is kept and joined to the next part."""
    import base64
    carry = b""
    for line in lines:
        if not line or not line.startswith("data:"):
            continue
        try:
            obj = json.loads(line[5:])
        except ValueError:
            continue
        for cand in obj.get("candidates", []):
            for part in cand.get("content", {}).get("parts", []):
                data = (part.get("inlineData") or {}).get("data")
                if not data:
                    continue
                pcm = carry + base64.b64decode(data)
                usable = len(pcm) - (len(pcm) % 2)
                carry = pcm[usable:]
                if usable:
                    yield pcm[:usable]


class RealCloud:
    """The same calls as the device: Groq for the reply, Gemini for speech. Uses trial/.env keys."""

    def __init__(self, log=print):
        env = load_env()
        self.groq = env.get("GROQ_API_KEY", "")
        self.gemini = env.get("GEMINI_API_KEY") or env.get("GOOGLE_TTS_API_KEY", "")
        self.log = log
        self.online = True
        self.last_speech_error = ""

    def stt(self, wav):
        """Groq Whisper: WAV bytes -> text. The same model the device uses."""
        import requests
        try:
            r = requests.post(dc.GROQ_BASE + "/audio/transcriptions",
                              headers={"Authorization": f"Bearer {self.groq}"},
                              files={"file": ("speech.wav", wav, "audio/wav")},
                              data={"model": dc.STT_MODEL, "response_format": "json", "temperature": 0},
                              timeout=60)
            if r.status_code != 200:
                self.log(f"EV ERROR speech-to-text: Groq {r.status_code} {r.text[:120]}")
                return ""
            return r.json().get("text", "").strip()
        except Exception as exc:
            self.log(f"EV ERROR speech-to-text: {exc}")
            return ""

    def think(self, history, text):
        import requests
        msgs = [{"role": "system", "content": dc.SYSTEM_PROMPT}]
        msgs += [{"role": r, "content": c} for r, c in history]
        msgs.append({"role": "user", "content": text})
        try:
            r = requests.post(dc.GROQ_BASE + "/chat/completions",
                              headers={"Authorization": f"Bearer {self.groq}"},
                              json={"model": dc.LLM_MODEL, "messages": msgs,
                                    "response_format": {"type": "json_object"}, "temperature": 0.7},
                              timeout=60)
            r.raise_for_status()
            data = json.loads(r.json()["choices"][0]["message"]["content"])
        except Exception as exc:
            self.log(f"EV ERROR brain: {exc}")
            return None
        emotion = data.get("emotion", "neutral")
        if emotion not in dc.EMOTIONS:
            emotion = "neutral"
        command = str(data.get("command", "") or "").strip()
        return data.get("reply", "").strip(), emotion, command

    def speech_stream(self, text):
        """Yields PCM pieces (16-bit, TTS_RATE) as Gemini streams them. Logs and stops on error."""
        import requests
        body = {"contents": [{"parts": [{"text": text}]}],
                "generationConfig": {"responseModalities": ["AUDIO"],
                                     "speechConfig": {"voiceConfig": {"prebuiltVoiceConfig":
                                                                      {"voiceName": "Kore"}}}}}
        url = f"https://generativelanguage.googleapis.com/v1beta/models/{dc.TTS_MODEL}:streamGenerateContent"
        try:
            r = requests.post(url, params={"key": self.gemini, "alt": "sse"}, json=body,
                              timeout=60, stream=True)
            if r.status_code != 200:
                self.log(f"EV ERROR speech: Gemini {r.status_code} {r.text[:200]}")
                return
            got = False
            for pcm in sse_audio(r.iter_lines(decode_unicode=True)):
                got = True
                yield pcm
            if not got:
                self.log("EV ERROR speech: Gemini sent no audio")
        except Exception as exc:
            self.log(f"EV ERROR speech: {exc}")


class FakeCloud:
    """Test double. Set online / replies / speech to control what the device sees."""

    def __init__(self, online=True, reply=("Hello there.", "happy"), speech=b"\x00\x00" * 100,
                 heard="hello"):
        self.online = online
        self.reply = reply
        self.speech_pcm = speech
        self.heard = heard
        self.thought = []

    def stt(self, wav):
        return self.heard

    def think(self, history, text):
        self.thought.append((list(history), text))
        r = tuple(self.reply)
        return (r[0], r[1], r[2] if len(r) > 2 else "")

    def speech_stream(self, text):
        if self.speech_pcm:
            yield self.speech_pcm
