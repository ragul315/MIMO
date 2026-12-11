"""MIMO desk simulator for Windows: the OLED, the two volume buttons, the serial console, the
event log, the speaker and the PC microphone, all on the PC, without the board.

Controls
  Space   hold to talk: speak while holding it, release to send (no wake word needed).
  Say "MIMO ..." into the PC microphone. The simulator listens all the time, like the device:
          only speech with the wake word goes to the cloud. Say just "MIMO" and then the
          command in the next few seconds. Turn listening off with "listen off" in the console.
  u / d   hold = volume-up / volume-down button (a click = one volume step)
  Type in the console box and press Enter for any device command (help, timer, focus, remind ...).
  Esc quits.

Uses the same keys as the device (trial/.env: GROQ_API_KEY, GEMINI_API_KEY). Without a working
Gemini key you still see the reply text; the speech falls back to a chime, as on the device.
"""

import os
import queue
import time
import threading
import tkinter as tk
from tkinter import font as tkfont

import device_core as dc
import pc_hardware as hw

HERE = os.path.dirname(os.path.abspath(__file__))
STATE_FILE = os.path.join(HERE, "state", "mimo_sim_state.json")
SCALE = 4
FRAME_MS = dc.EYES_FRAME_MS


def _build_hash():
    """Short hash of the simulator's source files, taken when this module is loaded."""
    import hashlib
    h = hashlib.sha1()
    for name in ("device_core.py", "pc_hardware.py", "mimo_sim.py"):
        with open(os.path.join(HERE, name), "rb") as f:
            h.update(f.read())
    return h.hexdigest()[:8]


BUILD = _build_hash()     # read at import, so it shows the code that is actually running


def build_stamp():
    return BUILD


class MimoSim:
    def __init__(self, root):
        self.root = root
        root.title("MIMO simulator")
        root.configure(bg="#1b1b1f")
        self.inbox = queue.Queue()          # log lines from background threads
        self.keys_down = set()
        self.release_pending = {}

        self.device = dc.Device(
            store=dc.Store.load(STATE_FILE),
            clock=hw.RealClock(),
            audio=hw.WinAudio(log=self.log_threadsafe),
            cloud=hw.RealCloud(log=self.log_threadsafe),
            emit=self.log_threadsafe,
            spawn=lambda fn, *a: threading.Thread(target=self._safe, args=(fn,) + a, daemon=True).start(),
        )
        self.device.audio.set_volume(self.device.store.volume)
        self.up = False
        self.dn = False

        self._build_ui()
        root.report_callback_exception = self._report_exception
        self.log_threadsafe("EV STATE idle")
        self.log_threadsafe(f"sim build {build_stamp()} (device_core, pc_hardware, mimo_sim)")
        self.log_threadsafe(f"MIMO sim {dc.__name__} ready. device token: {self.device.store.token}")
        self.mic_rate = self.device.audio.start_mic()
        if self.mic_rate:
            self.log_threadsafe("listening: say \"MIMO ...\", or hold SPACE to talk (keys: u / d for volume)")
        self.space_down = False
        self.root.bind("<KeyPress>", self._key_press)
        self.root.bind("<KeyRelease>", self._key_release)
        self.root.bind("<Escape>", lambda e: root.destroy())
        self.root.after(FRAME_MS, self._loop)

    # ---------- UI ----------
    def _build_ui(self):
        top = tk.Frame(self.root, bg="#1b1b1f")
        top.pack(padx=8, pady=8)
        self.canvas = tk.Canvas(top, width=128 * SCALE, height=64 * SCALE, bg="black",
                                highlightthickness=2, highlightbackground="#444")
        self.canvas.pack(side=tk.LEFT)
        self.oled_font = tkfont.Font(family="Courier New", size=-SCALE * 8, weight="bold")
        side = tk.Frame(top, bg="#1b1b1f")
        side.pack(side=tk.LEFT, padx=8, anchor="n")
        self.btn_up = tk.Button(side, text="VOL +  (u)", width=14, height=2)
        self.btn_dn = tk.Button(side, text="VOL -  (d)", width=14, height=2)
        self.btn_up.pack(pady=4)
        self.btn_dn.pack(pady=4)
        for b, which in ((self.btn_up, "up"), (self.btn_dn, "dn")):
            b.bind("<ButtonPress-1>", lambda e, w=which: self._set_btn(w, True))
            b.bind("<ButtonRelease-1>", lambda e, w=which: self._set_btn(w, False))
        self.status = tk.Label(side, text="", bg="#1b1b1f", fg="#8f8", justify=tk.LEFT, width=28,
                               anchor="w")
        self.status.pack(pady=8, anchor="w")

        # the conversation, small and scrollable, under the face
        talk = tk.Frame(self.root, bg="#1b1b1f")
        talk.pack(fill=tk.X, padx=8)
        self.replies = tk.Text(talk, height=5, width=60, wrap=tk.WORD, bg="#0f0f12", fg="#e8e8e8",
                               font=("Segoe UI", 10), state=tk.DISABLED)
        bar = tk.Scrollbar(talk, command=self.replies.yview)
        self.replies.config(yscrollcommand=bar.set)
        self.replies.tag_config("you", foreground="#9ad")
        self.replies.tag_config("mimo", foreground="#ffd27a")
        self.replies.pack(side=tk.LEFT, fill=tk.X, expand=True)
        bar.pack(side=tk.RIGHT, fill=tk.Y)

        bottom = tk.Frame(self.root, bg="#1b1b1f")
        bottom.pack(fill=tk.BOTH, expand=True, padx=8, pady=(0, 8))
        self.log = tk.Text(bottom, height=14, width=100, bg="#0f0f12", fg="#cfcfcf",
                           font=("Consolas", 9))
        self.log.pack(fill=tk.BOTH, expand=True)
        self.cmd = tk.Entry(bottom, font=("Consolas", 10))
        self.cmd.pack(fill=tk.X, pady=(4, 0))
        self.cmd.bind("<Return>", self._run_command)
        self.root.focus_set()                   # the window owns the keys until the console is clicked

    def _set_btn(self, which, down):
        if which == "up":
            self.up = down
        else:
            self.dn = down
        self.device.set_buttons(self.up, self.dn)

    # ---------- keys ----------
    def _report_exception(self, exc, val, tb):
        """Errors in window callbacks go to the log, not only to the terminal."""
        import traceback
        text = "".join(traceback.format_exception(exc, val, tb)).strip().replace("\n", " | ")
        self.log_threadsafe(f"EV ERROR {text}")

    def _safe(self, fn, *args):
        """Runs a background job; any error goes to the log."""
        try:
            fn(*args)
        except Exception as exc:
            self._report_exception(type(exc), exc, exc.__traceback__)

    def _typing(self):
        """True while the console box has the keyboard, so keys go to the text, not the device."""
        return isinstance(self.root.focus_get(), tk.Entry)

    def _key_press(self, e):
        k = (e.keysym or "").lower()
        if k == "space" and not self._typing():
            if not self.space_down:
                self.space_down = True
                self.device.talk_down()
            return
        if k not in ("u", "d") or self._typing():
            return
        self.release_pending.pop(k, None)     # autorepeat: a release was just queued, cancel it
        if k in self.keys_down:
            return
        self.keys_down.add(k)
        self._set_btn("up" if k == "u" else "dn", True)

    def _key_release(self, e):
        k = (e.keysym or "").lower()
        if k == "space":
            # a held key sends release+press pairs: wait a moment before deciding it was released
            self.release_pending["space"] = self.root.after(150, self._space_released)
            return
        if k not in ("u", "d"):
            return
        # Wait a moment: a key held down makes Windows send release+press pairs.
        self.release_pending[k] = self.root.after(150, lambda: self._really_release(k))

    def _space_released(self):
        self.release_pending.pop("space", None)
        if self.space_down:
            self.space_down = False
            self.device.talk_up()

    def _really_release(self, k):
        self.release_pending.pop(k, None)
        if k not in self.keys_down:
            return
        self.keys_down.discard(k)
        self._set_btn("up" if k == "u" else "dn", False)

    # ---------- console ----------
    def _run_command(self, _e):
        line = self.cmd.get().strip()
        self.cmd.delete(0, tk.END)
        if not line:
            return
        self.log_threadsafe(f"> {line}")
        reply = self.device.run_line(line)
        if reply:
            self.log_threadsafe(reply)
        self.root.focus_set()

    # ---------- logging from any thread ----------
    def log_threadsafe(self, line):
        now = time.time()
        stamp = time.strftime("%H:%M:%S", time.localtime(now)) + f".{int((now % 1) * 1000):03d}"
        self.inbox.put(f"{stamp}  {line}")

    def _show_turn(self, line):
        """What was heard and what MIMO said, in the small scrollable panel."""
        for key, tag, who in (("EV HEARD ", "you", "you: "), ("EV REPLY ", "mimo", "mimo: ")):
            pos = line.find(key)
            if pos >= 0:
                self.replies.config(state=tk.NORMAL)
                self.replies.insert(tk.END, who + line[pos + len(key):] + "\n", tag)
                self.replies.see(tk.END)
                self.replies.config(state=tk.DISABLED)
                return

    def _drain_log(self):
        while True:
            try:
                line = self.inbox.get_nowait()
            except queue.Empty:
                break
            self.log.insert(tk.END, line + "\n")
            self.log.see(tk.END)
            self._show_turn(line)
        lines =int(self.log.index("end-1c").split(".")[0])
        if lines > 400:
            self.log.delete("1.0", f"{lines - 300}.0")

    # ---------- frame loop (main thread) ----------
    def _loop(self):
        try:
            for chunk in self.device.audio.read_mic():      # the microphone, like the device's mic task
                self.device.feed_audio(chunk, self.mic_rate)
            self.device.tick()
            self._draw()
            self._drain_log()
            self.status.config(text=self._status_text())
        finally:
            self.root.after(FRAME_MS, self._loop)

    def _status_text(self):
        d = self.device
        mood = dc.MOODS[d.current_mood(d.clock.ms())]
        focus = ""
        if d.focus_end is not None:
            left = dc.remaining_ms(d.focus_end, d.clock.ms()) // 1000
            focus = f"\nfocus  {left // 60:02d}:{left % 60:02d}"
        alert = f"\nALERT  {d.alert}" if d.alert else ""
        listen = "on" if d.listening else "off"
        return (f"state  {d.state}\nmood   {mood}\nvolume {d.store.volume}/{dc.VOLUME_MAX}"
                f"\nclock  {d.clock.hhmm()}\nlisten {listen}{focus}{alert}")

    def _draw(self):
        scr = self.device.frame(face_only=True)   # the eyes always show; replies are in the panel below
        ppm = bytearray(b"P6 128 64 255\n")
        for v in scr.px:
            ppm += b"\xff\xff\xff" if v else b"\x00\x00\x00"
        img = tk.PhotoImage(data=bytes(ppm), format="PPM")
        img = img.zoom(SCALE, SCALE)
        self.canvas.delete("all")
        self._img = img                       # keep a reference, or tk drops it
        self.canvas.create_image(0, 0, anchor=tk.NW, image=img)
        for x, y, text, inverted in scr.texts:
            fg = "black" if inverted else "white"
            self.canvas.create_text(x * SCALE + 2, y * SCALE + 1, anchor=tk.NW, text=text,
                                    fill=fg, font=self.oled_font)


def main():
    root = tk.Tk()
    MimoSim(root)
    root.mainloop()


if __name__ == "__main__":
    main()
