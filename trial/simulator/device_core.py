"""MIMO device logic in Python: a mirror of phase3-firmware (mimo.ino, logic.h, jobs.h, store.h).

No window, no sound and no network live here. Those are plugged in through small objects
(cloud, audio, clock), so this file can run in tests and in the GUI (mimo_sim.py).

The constants, the parser, the reminder/alarm/focus rules, the eye animation (same LCG,
same spring numbers) and the screen layout follow the C++ code, so the output should match
the device's output for the same inputs.
"""

import json
import math
import os
import secrets
import struct
import threading
import time
from dataclasses import dataclass, field

# ---------------- constants (from config.h / logic.h) ----------------
VOLUME_MAX = 10
VOLUME_DEFAULT = 6
TTS_RATE = 24000
RESET_AFTER_MS = 180000
MAX_HISTORY = 6
FOCUS_DEFAULT_MIN = 15
ALARM_DURATION_MS = 15000
REMINDER_SHOW_MS = 8000
ALERT_FLASH_PERIOD_MS = 300
EYES_FRAME_MS = 40
BLINK_MS = 180
MAX_REMINDERS = 5
STYLE_CLASSIC, STYLE_ROUND, STYLE_ROBOT, STYLE_COUNT = 0, 1, 2, 3

GROQ_BASE = "https://api.groq.com/openai/v1"
STT_MODEL = "whisper-large-v3-turbo"
LLM_MODEL = "openai/gpt-oss-20b"
MIC_RATE = 16000
SILENCE_PEAK = 300          # below this peak level (of 32767) the recording is treated as silence
VAD_SPEECH_RMS = 1200       # same as config.h
VAD_SILENCE_RMS = 500
VAD_START_MS = 200
VAD_END_MS = 700
LISTEN_MAX_MS = 6000
MAX_RECORD_SECONDS = 10       # push-to-talk limit, same as config.h
ROBOT_VOICE = True            # speech gets a robotic sound (ring modulation + coarse steps)
ROBOT_CARRIER_HZ = 50
ROBOT_STEP = 512             # quantize to this step (of 32768): gritty, like an old robot


def robot_pcm(pcm, phase, rate=24000):
    """Robotic voice: multiply by a 50 Hz sine (ring modulation), then coarsen the levels.
    phase keeps the sine continuous across the pieces of one speech. Returns (pcm, new phase)."""
    out = bytearray(len(pcm))
    n = len(pcm) // 2
    for i in range(n):
        s = struct.unpack_from("<h", pcm, 2 * i)[0]
        carrier = math.sin(2 * math.pi * ROBOT_CARRIER_HZ * (phase + i) / rate)
        v = int(s * carrier)
        q = abs(v) // ROBOT_STEP * ROBOT_STEP       # truncate toward zero, like the firmware
        v = q if v >= 0 else -q
        struct.pack_into("<h", out, 2 * i, max(-32768, min(32767, v)))
    return bytes(out), phase + n
COMMAND_WAIT_MS = 8000
PREROLL_MS = 300
WAKE_WORDS = ("mimo", "mymo", "mimmo", "meemo", "mimoh", "meemaw", "mimoo", "mino", "mimu")
TTS_MODEL = "gemini-3.1-flash-tts-preview"     # streams audio: the first sound comes in ~1.5 s

MOODS = ["neutral", "happy", "sad", "surprised", "thinking", "sleepy"]
EMOTIONS = ["neutral", "happy", "sad", "surprised", "thinking", "sleepy"]
MOOD_NEUTRAL, MOOD_HAPPY, MOOD_SAD, MOOD_SURPRISED, MOOD_THINKING, MOOD_SLEEPY = range(6)

SYSTEM_PROMPT = (
    "You are MIMO, a friendly small desk companion. Reply in the same language the user spoke "
    "(English, Tamil, Telugu or Malayalam). Keep replies to one or two short sentences. "
    "Respond ONLY with JSON: {\"reply\": \"<what you say>\", \"emotion\": \"<one of: "
    "neutral|happy|sad|surprised|thinking|sleepy>\", \"command\": \"<empty, or exactly one of: "
    "timer SECONDS | focus MINUTES | remind HH:MM TEXT | alarm HH:MM | mood NAME>\"}. "
    "Use a command only when the user asks you to set a timer, focus session, reminder, alarm or mood."
)
ALLOWED_COMMANDS = ("timer ", "focus ", "remind ", "alarm ", "mood ")


def lround(x):
    """C's lroundf: round half away from zero."""
    return int(math.copysign(math.floor(abs(x) + 0.5), x))


def mod_hhmm_ok(h, m):
    return 0 <= h <= 23 and 0 <= m <= 59


def parse_hhmm(s):
    """'7:05', '07:05', '19:30' -> minute of day, or None (same rules as parseHHMM)."""
    h = m = 0
    digits = 0
    i = 0
    while i < len(s) and s[i].isdigit() and digits < 2:
        h = h * 10 + int(s[i])
        i += 1
        digits += 1
    if digits == 0 or i >= len(s) or s[i] != ":":
        return None
    i += 1
    digits = 0
    while i < len(s) and s[i].isdigit() and digits < 2:
        m = m * 10 + int(s[i])
        i += 1
        digits += 1
    if digits != 2 or (i < len(s) and s[i] != " "):
        return None
    if not mod_hhmm_ok(h, m):
        return None
    return h * 60 + m


def format_hhmm(minute):
    return f"{(minute // 60) % 24:02d}:{minute % 60:02d}"


def slot_due(active, minute, last_day, minute_of_day, day):
    """Returns (due, new_last_day). Fires once per day at its minute."""
    if not active or minute != minute_of_day or last_day == day:
        return False, last_day
    return True, day


def remaining_ms(end_ms, now_ms):
    d = end_ms - now_ms
    return d if d > 0 else 0


def mood_from_name(name):
    return MOODS.index(name) if name in MOODS else MOOD_NEUTRAL


# ---------------- commands (same rules as parseCommand) ----------------
@dataclass
class Command:
    type: str = "none"
    num: int = 0
    minute: int = 0
    text: str = ""


def parse_command(line):
    line = line.rstrip("\r\n")
    stripped = line.lstrip(" ")
    if not stripped:
        return None

    def next_word(s):
        s = s.lstrip(" ")
        i = 0
        while i < len(s) and s[i] != " ":
            i += 1
        return s[:i].lower(), s[i:].lstrip(" ")

    w, rest = next_word(stripped)
    c = Command()
    if w == "a":
        c.text = rest.rstrip(" ")
        c.type = "alert" if c.text else "unknown"
    elif w == "k":
        c.type = "clear_alert"
    elif w in ("help", "?"):
        c.type = "help"
    elif w in ("status", "s"):
        c.type = "status"
    elif w == "timer":
        n, _ = next_word(rest)
        c.num = int(n) if n.isdigit() else 0
        c.type = "timer" if 1 <= c.num <= 86400 else "unknown"
    elif w == "focus":
        arg, _ = next_word(rest)
        if arg == "stop":
            c.type = "focus_stop"
        else:
            n = int(arg) if arg.isdigit() else (FOCUS_DEFAULT_MIN if not arg else 0)
            if 1 <= n <= 180:
                c.type, c.num = "focus_start", n
            else:
                c.type = "unknown"
    elif w == "remind":
        t, after = next_word(rest)
        m = parse_hhmm(t)
        if m is not None and after:
            c.type, c.minute, c.text = "remind_add", m, after.rstrip(" ")
        else:
            c.type = "unknown"
    elif w in ("reminders", "r"):
        c.type = "remind_list"
    elif w == "del":
        n, _ = next_word(rest)
        c.num = int(n) if n.isdigit() else 0
        c.type = "remind_del" if 1 <= c.num <= MAX_REMINDERS else "unknown"
    elif w == "alarm":
        t, _ = next_word(rest)
        if t == "off":
            c.type = "alarm_off"
        else:
            m = parse_hhmm(t)
            if m is not None:
                c.type, c.minute = "alarm_set", m
            else:
                c.type = "unknown"
    elif w == "vol":
        n, _ = next_word(rest)
        if n[:1].isdigit():
            c.type, c.num = "volume", int(n) if n.isdigit() else 0
        else:
            c.type = "unknown"
    elif w == "mood":
        c.text = rest.rstrip(" ")
        c.type = "mood" if c.text else "unknown"
    elif w == "eyes":
        n, _ = next_word(rest)
        if n[:1].isdigit() and int(n) < STYLE_COUNT:
            c.type, c.num = "eyes", int(n)
        else:
            c.type = "unknown"
    elif w == "listen":
        n, _ = next_word(rest)
        c.type = "listen" if n in ("on", "off") else "unknown"
        c.num = 1 if n == "on" else 0
    elif w == "play":
        n, _ = next_word(rest)
        c.text = n
        c.type = "play" if n else "unknown"
    else:
        c.type = "unknown"
    return c


# ---------------- eye animation (same numbers as logic.h) ----------------
class Lcg:
    def __init__(self, seed):
        self.s = seed & 0xFFFFFFFF

    def next(self):
        self.s = (self.s * 1664525 + 1013904223) & 0xFFFFFFFF
        return self.s

    def rand(self, lo, hi):
        return lo + (self.next() % (hi - lo) if hi > lo else 0)


@dataclass
class Spring:
    x: float = 0.0
    v: float = 0.0

    def step(self, target, k, damping):
        self.v = (self.v + (target - self.x) * k) * damping
        self.x += self.v


class EyeAnim:
    def __init__(self, now, seed):
        self.rng = Lcg(seed)
        self.open = Spring(1.0, 0.0)
        self.look_x = Spring()
        self.look_y = Spring()
        self.next_blink = now + self.rng.rand(2000, 5000)
        self.blink_start = 0
        self.blinking = False
        self.next_glance = now + self.rng.rand(3000, 7000)
        self.glance_end = 0
        self.glance_x = 0.0

    def tick(self, now, mood):
        blink_k = 1.0
        if not self.blinking and now >= self.next_blink:
            self.blinking = True
            self.blink_start = now
        if self.blinking:
            t = now - self.blink_start
            if t < BLINK_MS:
                u = t / BLINK_MS
                blink_k = abs(2.0 * u - 1.0)
            else:
                self.blinking = False
                blink_k = 1.0
                twice = self.rng.rand(0, 4) == 0
                self.next_blink = now + (200 if twice else self.rng.rand(2000, 6000))

        if now >= self.next_glance:
            self.glance_x = float(self.rng.rand(0, 201) - 100) / 100.0
            self.glance_end = now + 700
            self.next_glance = now + self.rng.rand(3000, 7000)
        glance_target = self.glance_x if now < self.glance_end else 0.0

        open_target, ly_target = 1.0, 0.0
        if mood == MOOD_HAPPY:
            open_target = 0.45
        elif mood == MOOD_SAD:
            open_target, ly_target = 0.75, 0.35
        elif mood == MOOD_SURPRISED:
            open_target = 1.25
        elif mood == MOOD_THINKING:
            ly_target = -0.5
        elif mood == MOOD_SLEEPY:
            open_target = 0.35

        self.open.step(open_target, 0.35, 0.6)
        self.look_x.step(glance_target, 0.12, 0.7)
        self.look_y.step(ly_target, 0.12, 0.7)

        o = self.open.x * blink_k
        o = min(max(o, 0.0), 1.3)
        lx = min(max(self.look_x.x, -1.0), 1.0)
        ly = min(max(self.look_y.x, -1.0), 1.0)
        return o, lx, ly


def eye_body(side, open_, style):
    cx = 64 + side * 26
    cy = 32
    w = 28 if style == STYLE_ROBOT else 32
    h_full = w if style == STYLE_ROUND else 36
    h = lround(h_full * open_)
    h = min(max(h, 2), 46)
    if style == STYLE_ROUND:
        r = min(h, w) // 2
    elif style == STYLE_ROBOT:
        r = 2
    else:
        r = 9
    return (cx - w // 2, cy - h // 2, w, h, r)


def pupil_rect(body, style, look_x, look_y):
    x0, y0, w, h, _ = body
    if style == STYLE_ROBOT or h < 10:
        return None
    pw = w * 2 // 5
    ph = h * 2 // 5
    cx = x0 + w // 2 + lround(look_x * (w * 0.22))
    cy = y0 + h // 2 + lround(look_y * (h * 0.2))
    x = cx - pw // 2
    y = cy - ph // 2
    x = min(max(x, x0 + 2), x0 + w - pw - 2)
    y = min(max(y, y0 + 2), y0 + h - ph - 2)
    return (x, y, pw, ph, 2)


# ---------------- the screen (1 = white, 0 = black) ----------------
class Screen:
    W, H = 128, 64

    def __init__(self):
        self.px = bytearray(self.W * self.H)
        self.texts = []    # (x, y, text, white_on_black)

    def clear(self):
        self.px = bytearray(self.W * self.H)
        self.texts = []

    def fill_rect(self, x, y, w, h, v):
        for yy in range(max(y, 0), min(y + h, self.H)):
            row = yy * self.W
            for xx in range(max(x, 0), min(x + w, self.W)):
                self.px[row + xx] = v

    def fill_round_rect(self, x, y, w, h, r, v):
        r = min(r, w // 2, h // 2)
        if r <= 0:
            return self.fill_rect(x, y, w, h, v)
        for i in range(h):
            if i < r:
                dy = r - i - 0.5
                dx = math.sqrt(max(0.0, r * r - dy * dy))
                inset = r - dx
            elif i >= h - r:
                dy = i - (h - r) + 0.5
                dx = math.sqrt(max(0.0, r * r - dy * dy))
                inset = r - dx
            else:
                inset = 0
            left = x + math.ceil(inset)
            right = x + w - math.ceil(inset)
            yy = y + i
            if 0 <= yy < self.H:
                for xx in range(max(left, 0), min(right, self.W)):
                    self.px[yy * self.W + xx] = v

    def text(self, x, y, s, inverted=False):
        self.texts.append((x, y, s, inverted))


# ---------------- settings store (mimics NVS) ----------------
@dataclass
class Store:
    path: str = ""
    reminders: list = field(default_factory=lambda: [
        {"minute": 0, "active": 0, "text": "", "last_day": -1} for _ in range(MAX_REMINDERS)])
    alarm: dict = field(default_factory=lambda: {"minute": 0, "active": 0, "last_day": -1})
    volume: int = VOLUME_DEFAULT
    focus_minutes: int = FOCUS_DEFAULT_MIN
    eye_style: int = STYLE_CLASSIC
    token: str = ""

    @classmethod
    def load(cls, path):
        s = cls(path=path)
        if path and os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                data = json.load(f)
            for k, v in data.items():
                if hasattr(s, k):
                    setattr(s, k, v)
        if not s.token:
            s.token = secrets.token_hex(6)
        s.volume = min(max(int(s.volume), 0), VOLUME_MAX)
        if not (0 <= s.eye_style < STYLE_COUNT):
            s.eye_style = STYLE_CLASSIC
        s.save()
        return s

    def save(self):
        if not self.path:
            return
        os.makedirs(os.path.dirname(self.path) or ".", exist_ok=True)
        data = {k: getattr(self, k) for k in ("reminders", "alarm", "volume", "focus_minutes",
                                              "eye_style", "token")}
        with open(self.path, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2)

    def free_reminder(self):
        for i, r in enumerate(self.reminders):
            if not r["active"]:
                return i
        return -1



# ---------------- voice activity and wake word (mirror of logic.h) ----------------
def rms16(pcm):
    from array import array
    a = array("h")
    a.frombytes(pcm[:len(pcm) // 2 * 2])
    if not a:
        return 0
    return int(math.sqrt(sum(x * x for x in a) / len(a)))


def peak16(pcm):
    from array import array
    a = array("h")
    a.frombytes(pcm[:len(pcm) // 2 * 2])
    return max((abs(x) for x in a), default=0)


class Vad:
    def __init__(self):
        self.in_speech = False
        self.speech_ms = 0
        self.silence_ms = 0


def vad_feed(v, rms, chunk_ms):
    """Returns "start", "end" or None. Speech starts after 200 ms of loud sound, ends after 700 ms of quiet."""
    if not v.in_speech:
        if rms >= VAD_SPEECH_RMS:
            v.speech_ms += chunk_ms
            if v.speech_ms >= VAD_START_MS:
                v.in_speech, v.silence_ms = True, 0
                return "start"
        else:
            v.speech_ms = 0
        return None
    if rms < VAD_SILENCE_RMS:
        v.silence_ms += chunk_ms
        if v.silence_ms >= VAD_END_MS:
            v.in_speech, v.speech_ms = False, 0
            return "end"
    else:
        v.silence_ms = 0
    return None


def wake_match(text):
    """(True, rest) if the wake word is in the text as a whole word; rest is what follows it."""
    low = text.lower()
    for w in WAKE_WORDS:
        start = 0
        while True:
            p = low.find(w, start)
            if p < 0:
                break
            end = p + len(w)
            before_ok = p == 0 or not low[p - 1].isalnum()
            after_ok = end >= len(low) or not low[end].isalnum()
            if before_ok and after_ok:
                k = end
                while k < len(text) and not text[k].isalnum():
                    k += 1
                return True, text[k:].rstrip()
            start = p + 1
    return False, ""


def wav_header(data_bytes, rate):
    import struct
    return (b"RIFF" + struct.pack("<I", 36 + data_bytes) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) +
            b"data" + struct.pack("<I", data_bytes))


# ---------------- device ----------------
class Device:
    """The MIMO state machine. Call tick() about every 40 ms; call run_line() for commands."""

    def __init__(self, store, clock, audio, cloud, emit=None, spawn=None):
        self.store = store
        self.clock = clock
        self.audio = audio
        self.cloud = cloud
        self.emit_fn = emit or (lambda line: None)
        self.spawn = spawn or (lambda fn, *a: fn(*a))   # threads in the GUI, direct in tests
        self.lock = threading.RLock()
        self.speech_lock = threading.Lock()   # one speech at a time, like the device's audio task

        self.state = "idle"
        self.mood = MOOD_NEUTRAL
        self.mood_until = 0
        self.footer = ""
        self.overlay = None            # (title, body, until_ms)
        self.alert = None              # alert text, or None
        self.focus_end = None          # ms, or None
        self.timer_end = None          # ms, or None (a plain timer, "timer 10")
        self.talking = False
        self.turn_t0 = 0               # when the current talk started, for the DEBUG timings
        self.listening = True          # wake-word listening ("listen off" turns it off)
        self.speaking_until = 0        # the mic is ignored while the device is talking
        self.cap = None                # None, "wake" (listening) or "command" (after MIMO alone)
        self.cap_buf = bytearray()
        self.cap_vad = Vad()
        self.cap_t0 = 0
        self.cap_rate = MIC_RATE
        self.preroll = bytearray()
        self.history = []              # (role, content)
        self.last_turn_ms = 0
        self.eye = EyeAnim(clock.ms(), 12345)
        self._btn = {"up": False, "dn": False, "up_t": 0, "dn_t": 0, "up_s": False, "dn_s": False,
                     "prev_up": False, "prev_dn": False, "combo": False, "both_since": 0}
        self._last_sched = -10**9

    # ----- output helpers -----
    def emit(self, key, value):
        self.emit_fn(f"EV {key} {value}")

    def set_state(self, s):
        if s == self.state:
            return
        self.state = s
        self.emit("STATE", s)
        if s == "thinking":
            self.mood, self.mood_until = MOOD_THINKING, 0
        elif s == "idle" and self.mood_until == 0:
            self.mood = MOOD_NEUTRAL

    def set_mood(self, m, until_ms):
        self.mood, self.mood_until = m, until_ms
        self.emit("MOOD", MODULE_MOOD_NAMES[m])

    def current_mood(self, now):
        if self.mood_until and now >= self.mood_until:
            self.mood, self.mood_until = MOOD_NEUTRAL, 0
        return self.mood

    def show_overlay(self, title, body, ms, now):
        self.overlay = (title, body, now + ms)

    def set_footer(self, s):
        self.footer = s[:23]

    def _volume_changed(self, now, volume):
        self.store.volume = volume
        self.audio.set_volume(volume)
        self.store.save()
        self.show_overlay("Volume", str(volume), 1500, now)
        self.emit("VOLUME", str(volume))

    # ----- commands (serial, web, GUI) -----
    def help_text(self):
        return ("a TEXT | k | timer SECONDS | focus [N|stop] | remind HH:MM TEXT | reminders | del N | "
                "alarm HH:MM|off | vol N | mood NAME | eyes 0-2 | play NAME | listen on|off | status")

    def status_json(self):
        now = self.clock.ms()
        left = remaining_ms(self.focus_end, now) // 1000 if self.focus_end else 0
        return json.dumps({
            "state": self.state, "mood": MODULE_MOOD_NAMES[self.current_mood(now)],
            "volume": self.store.volume, "focusSecondsLeft": left, "alert": self.alert is not None,
            "alarm": bool(self.store.alarm["active"]), "clock": self.clock.hhmm(),
        })

    def run_line(self, line):
        """Runs one command line. Returns the reply text, like mimoRunLine()."""
        with self.lock:
            c = parse_command(line)
            if c is None or c.type == "none":
                return ""
            now = self.clock.ms()
            t = c.type
            if t == "help":
                return self.help_text()
            if t == "status":
                return self.status_json()
            if t == "alert":
                self.alert = c.text
                self.emit("ALERT", c.text)
                self._tone("chime", 700)
                self.spawn(self._speak, "It is time to take a break.")
                return "alert on"
            if t == "clear_alert":
                self.alert = None
                self.emit("ALERT", "clear")
                return "alert cleared"
            if t == "listen":
                self.listening = c.num == 1
                self.emit("LISTEN", "on" if self.listening else "off")
                return "listening for MIMO" if self.listening else "listening off"
            if t == "timer":
                self.timer_end = now + c.num * 1000
                self.emit("TIMER", f"start {c.num} s")
                return f"timer {c.num} s started"
            if t == "focus_start":
                self.focus_end = now + c.num * 60000
                self.emit("FOCUS", "start")
                return f"focus started, {c.num} min"
            if t == "focus_stop":
                self.focus_end = None
                self.emit("FOCUS", "stop")
                return "focus stopped"
            if t == "remind_add":
                slot = self.store.free_reminder()
                if slot < 0:
                    return "reminders full (5)"
                self.store.reminders[slot] = {"minute": c.minute, "active": 1, "text": c.text,
                                              "last_day": -1}
                self.store.save()
                return f"reminder {slot + 1} saved"
            if t == "remind_list":
                out = []
                for i, r in enumerate(self.store.reminders):
                    if r["active"]:
                        out.append(f"{i + 1}. {format_hhmm(r['minute'])} {r['text']}")
                return "\n".join(out) if out else "no reminders"
            if t == "remind_del":
                r = self.store.reminders[c.num - 1]
                if not r["active"]:
                    return f"no reminder {c.num}"
                r["active"] = 0
                self.store.save()
                return f"reminder {c.num} removed"
            if t == "alarm_set":
                self.store.alarm = {"minute": c.minute, "active": 1, "last_day": -1}
                self.store.save()
                return "alarm set"
            if t == "alarm_off":
                self.store.alarm["active"] = 0
                self.store.save()
                return "alarm off"
            if t == "volume":
                v = min(c.num, VOLUME_MAX)
                self._volume_changed(now, v)
                return f"volume {v}"
            if t == "mood":
                self.set_mood(mood_from_name(c.text), now + 10000)
                return f"mood {c.text}"
            if t == "eyes":
                self.store.eye_style = c.num
                self.store.save()
                return f"eyes style {c.num}"
            if t == "play":
                self.spawn(self._play_clip, c.text)
                return f"playing {c.text}"
            return "unknown command, type help"

    # ----- scheduled events (every 500 ms, like schedule()) -----
    def schedule(self, now):
        mins, day = self.clock.minute_and_day()
        if mins is None:
            return
        for i, r in enumerate(self.store.reminders):
            due, r["last_day"] = slot_due(r["active"], r["minute"], r["last_day"], mins, day)
            if due:
                self.emit("REMINDER", r["text"])
                self.show_overlay("REMINDER", r["text"], REMINDER_SHOW_MS, now)
                self.spawn(self._speak, r["text"])
                self.store.save()
        a = self.store.alarm
        due, a["last_day"] = slot_due(a["active"], a["minute"], a["last_day"], mins, day)
        if due:
            self.emit("ALARM", "ring")
            self.show_overlay("ALARM", "Wake up", ALARM_DURATION_MS, now)
            self._tone("alarm", ALARM_DURATION_MS)
            self.store.save()
        if self.timer_end is not None and remaining_ms(self.timer_end, now) == 0:
            self.timer_end = None
            self.emit("TIMER", "done")
            self.show_overlay("TIMER", "Time is up!", 10000, now)
            self._tone("chime", 900)
            self.spawn(self._speak, "Your timer is finished.")
        if self.focus_end is not None and remaining_ms(self.focus_end, now) == 0:
            self.focus_end = None
            self.emit("FOCUS", "done")
            self.show_overlay("FOCUS DONE", "Time for a break", 10000, now)
            self._tone("chime", 900)
            self.spawn(self._speak, "Focus session finished. Time for a break.")

    # ----- buttons (debounced 25 ms, like buttonsPoll) -----
    def set_buttons(self, up, dn):
        """Raw pressed state of the two volume buttons, from the GUI keys."""
        with self.lock:
            now = self.clock.ms()
            b = self._btn
            if up != b["up"]:
                b["up"], b["up_t"] = up, now
            if dn != b["dn"]:
                b["dn"], b["dn_t"] = dn, now

    def debug(self, msg):
        """DEBUG line with the time since the talk started (or since boot, when not talking)."""
        self.emit("DEBUG", f"+{self.clock.ms() - self.turn_t0} ms {msg}")

    def _handle_wav(self, wav):
        """Recorded speech: speech-to-text first, then the same path as typed text."""
        t = self.clock.ms()
        rate = int.from_bytes(wav[24:28], "little") or MIC_RATE   # the rate is in the WAV header
        seconds = (len(wav) - 44) / 2 / rate
        self.debug(f"recorded {seconds:.2f} s of audio ({len(wav)} bytes), sending to speech-to-text")
        if not self.cloud.online:
            self._offline()
            return
        peak = 0
        for i in range(44, len(wav) - 1, 2):
            s = int.from_bytes(wav[i:i + 2], "little", signed=True)
            peak = max(peak, abs(s))
        if peak < SILENCE_PEAK:
            self.debug(f"silence (peak {peak}), not sent to speech-to-text")
            self._handle_utterance("")
            return
        text = self.cloud.stt(wav)
        self.debug(f"speech-to-text took {self.clock.ms() - t} ms, heard: {text!r}")
        self._handle_utterance(text)

    def _play_pcm(self, pcm):
        self.speaking_until = self.clock.ms() + len(pcm) * 1000 // (2 * TTS_RATE) + 300
        self.audio.play_pcm(pcm)

    def _tone(self, kind, ms):
        self.speaking_until = self.clock.ms() + ms + 200
        self.audio.tone(kind, ms)

    def talk_down(self):
        """Space pressed: record until it is released (push-to-talk, no wake word needed)."""
        with self.lock:
            if self.cap == "talk":
                return
            now = self.clock.ms()
            self.cap, self.cap_buf, self.cap_vad = "talk", bytearray(), Vad()
            self.cap_t0 = now
            self.turn_t0 = now
            self.set_state("listening")

    def talk_up(self):
        """Space released: send what was recorded."""
        with self.lock:
            if self.cap != "talk":
                return
            self._finish_capture(bytes(self.cap_buf), self.cap_rate)

    def feed_audio(self, pcm, rate, now=None):
        """One chunk of microphone audio (16-bit mono PCM). Called from the mic thread."""
        now = self.clock.ms() if now is None else now
        with self.lock:
            if self.cap == "talk":                 # push-to-talk: keep everything until release
                self.cap_buf += pcm
                if len(self.cap_buf) // 2 >= MAX_RECORD_SECONDS * rate:
                    self._finish_capture(bytes(self.cap_buf), rate)
                return
            if not self.listening or now < self.speaking_until:
                return
            if self.cap is None:
                self.cap, self.cap_buf, self.cap_vad = "wake", bytearray(), Vad()
                self.cap_t0, self.cap_rate, self.preroll = now, rate, bytearray()
            chunk_ms = len(pcm) // 2 * 1000 // rate
            level = rms16(pcm)
            ev = vad_feed(self.cap_vad, level, chunk_ms)
            if ev == "start":
                self.debug(f"speech heard (level {level}, {self.cap})")
            elif ev == "end":
                self.debug(f"speech ended after {len(self.cap_buf) // 2 * 1000 // rate} ms")
            if ev == "start":
                if self.cap == "wake":
                    self.cap_buf += self.preroll
                    self.turn_t0 = now
                self.cap_buf += pcm
            elif self.cap_vad.in_speech:
                self.cap_buf += pcm
            elif self.cap == "wake":
                keep = PREROLL_MS * rate // 1000 * 2
                self.preroll = (self.preroll + pcm)[-keep:]
            if (self.cap == "command" and not self.cap_vad.in_speech and not self.cap_buf
                    and now - self.cap_t0 > COMMAND_WAIT_MS):
                self.cap = None
                self.set_state("idle")
                self._tone("listen_end", 120)
                return
            too_long = len(self.cap_buf) // 2 >= LISTEN_MAX_MS * rate // 1000
            if ev == "end" or too_long:
                self._finish_capture(bytes(self.cap_buf), rate)

    def _finish_capture(self, pcm, rate):
        kind = self.cap
        self.cap, self.cap_buf = None, bytearray()
        if kind == "command":
            self._tone("listen_end", 120)         # beep: listening stops
        if len(pcm) < rate // 3 * 2:                  # under about 0.33 s: nothing to send
            if kind == "command":
                self.set_state("idle")
            return
        wav = wav_header(len(pcm), rate) + pcm
        self.spawn(self._handle_wake if kind == "wake" else self._handle_wav, wav)
        if kind == "talk":
            self.set_state("thinking")

    def _handle_wake(self, wav):
        """Something was said while listening. Only "MIMO ..." goes on to the cloud."""
        t = self.clock.ms()
        if not self.cloud.online or peak16(wav[44:]) < SILENCE_PEAK:
            return
        text = self.cloud.stt(wav)
        self.debug(f"listened ({self.clock.ms() - t} ms, peak {peak16(wav[44:])}, rms {rms16(wav[44:])}): {text!r}")
        matched, rest = wake_match(text)
        if not matched:
            return
        self.debug("wake word heard")
        with self.lock:
            self.emit("WAKE", "heard")
            self.show_overlay("MIMO", "Yes?", 3000, self.clock.ms())
        self._tone("chime", 150)
        if rest:
            self._handle_utterance(rest)              # "MIMO, what time is it"
        else:
            with self.lock:                           # "MIMO" alone: record the command next
                self.cap, self.cap_buf, self.cap_vad = "command", bytearray(), Vad()
                self.cap_t0 = self.clock.ms()
                self.turn_t0 = self.cap_t0
                self.set_state("listening")
            self._tone("listen_start", 120)           # beep: listening for the command starts

    def _buttons(self, now):
        b = self._btn
        if now - b["up_t"] >= 25:
            b["up_s"] = b["up"]
        if now - b["dn_t"] >= 25:
            b["dn_s"] = b["dn"]
        up, dn = b["up_s"], b["dn_s"]
        # Talk is the Space key (set_talk). Holding both volume buttons only blocks volume changes.
        both = up and dn
        if both:
            b["combo"] = True
        if not both and b["prev_up"] and not up and not b["combo"]:
            self._volume_changed(now, min(self.store.volume + 1, VOLUME_MAX))
        if not both and b["prev_dn"] and not dn and not b["combo"]:
            self._volume_changed(now, max(self.store.volume - 1, 0))
        if not up and not dn:
            b["combo"] = False
        b["prev_up"], b["prev_dn"] = up, dn

    def tick(self):
        with self.lock:
            now = self.clock.ms()
            self._buttons(now)
            if now - self._last_sched >= 500:
                self._last_sched = now
                self.schedule(now)
            if self.mood_until and now >= self.mood_until:
                self.current_mood(now)

    # ----- cloud pipeline (jobs.h) -----
    def _handle_utterance(self, text):
        with self.lock:
            self.set_state("thinking")
        if not text or not text.strip():
            with self.lock:
                self.set_footer("Didn't catch that")
                self.set_state("idle")
            return
        with self.lock:
            self.emit("HEARD", text)
            self.show_overlay("You said", text, 6000, self.clock.ms())
        if not self.cloud.online:
            self._offline()
            return
        now = self.clock.ms()
        if now - self.last_turn_ms > RESET_AFTER_MS:
            self.history = []
        t = self.clock.ms()
        reply = self.cloud.think(self.history, text)
        self.debug(f"reply took {self.clock.ms() - t} ms")
        if reply is None:
            with self.lock:
                self.set_footer("Brain offline. Try again.")
            self._offline()
            return
        reply_text, emotion, command = reply
        with self.lock:
            self.history += [("user", text), ("assistant", reply_text)]
            self.history = self.history[-MAX_HISTORY:]
            self.last_turn_ms = self.clock.ms()
            self.set_mood(mood_from_name(emotion), self.clock.ms() + 6000)
            self.emit("REPLY", reply_text)
            self.debug(f"says ({emotion}): {reply_text!r}")
            self.show_overlay("MIMO", reply_text, 9000, self.clock.ms())
            if command and command.lower().startswith(ALLOWED_COMMANDS):
                result = self.run_line(command)
                self.emit("COMMAND", f"{command} -> {result}")
                self.debug(f"ran command {command!r}: {result}")
            elif command:
                self.debug(f"command ignored (not allowed): {command!r}")
        self._speak_now(reply_text)
        with self.lock:
            self.set_state("idle")

    def _speak_now(self, text):
        """Speaks text as the audio streams in. Falls back to a chime if no audio comes."""
        with self.speech_lock:
            total = self._play_stream(self.cloud.speech_stream(text) if self.cloud.online else iter(()))
        if total == 0:
            self.debug("no speech (TTS failed or offline), playing the chime")
            self._tone("chime", 800)

    def _play_stream(self, chunks):
        """Plays PCM pieces as they arrive. Returns the number of bytes played."""
        t0 = self.clock.ms()
        total = 0
        self.speaking_until = t0 + 60_000          # the mic stays off while the speech streams
        self.audio.stream_open()
        try:
            for piece in chunks:
                if not piece:
                    continue
                if total == 0:
                    self.debug(f"first speech audio after {self.clock.ms() - t0} ms")
                total += len(piece)
                self.audio.stream_write(piece)
        finally:
            self.audio.stream_close()
            self.speaking_until = self.clock.ms() + 300
        self.debug(f"speech finished after {self.clock.ms() - t0} ms, {total} bytes")
        return total

    def _speak(self, text):
        self._speak_now(text)

    def _play_clip(self, name):
        self.audio.play_clip(name)

    def _offline(self):
        with self.lock:
            self.emit("STATUS", "No internet. Try again later.")
            self.set_state("offline")
        self.audio.play_clip("offline_en")
        with self.lock:
            self.set_state("idle")

    # ----- the screen (drawFrame) -----
    def frame(self, now=None, face_only=False):
        """Returns the Screen for this instant, drawn like drawFrame().
        face_only skips the reply overlay, so the eyes stay on screen (the reply text is shown elsewhere)."""
        now = self.clock.ms() if now is None else now
        scr = Screen()
        if self.alert is not None:
            flash_on = (now // ALERT_FLASH_PERIOD_MS) % 2 == 0
            if flash_on:
                scr.fill_rect(0, 0, 128, 64, 1)
            fg = 0 if flash_on else 1
            scr.text(0, 4, "TAKE A BREAK", inverted=flash_on)
            for line in range(3):
                part = self.alert[line * 21:(line + 1) * 21]
                if not part:
                    break
                scr.text(0, 24 + line * 11, part, inverted=flash_on)
            _ = fg
            return scr
        if self.overlay and now < self.overlay[2] and not face_only:
            title, body, _ = self.overlay
            scr.text(0, 0, title)
            for line in range(3):
                part = body[line * 21:(line + 1) * 21]
                if not part and line * 21 >= len(body):
                    break
                scr.text(0, 16 + line * 12, part)
            return scr
        self.overlay = None
        o, lx, ly = self.eye.tick(now, self.current_mood(now))
        style = self.store.eye_style
        for side in (-1, 1):
            body = eye_body(side, o, style)
            x, y, w, h, r = body
            scr.fill_round_rect(x, y, w, h, r, 1)
            p = pupil_rect(body, style, lx, ly)
            if p:
                scr.fill_round_rect(p[0], p[1], p[2], p[3], p[4], 0)
        if self.focus_end is not None:
            s = remaining_ms(self.focus_end, now) // 1000
            footer = f"Focus {s // 60:02d}:{s % 60:02d}"
        elif self.footer:
            footer = self.footer
        else:
            footer = self.clock.hhmm()
        scr.fill_rect(0, 56, 128, 8, 0)
        scr.text(0, 56, footer[:21])
        return scr


MODULE_MOOD_NAMES = MOODS
