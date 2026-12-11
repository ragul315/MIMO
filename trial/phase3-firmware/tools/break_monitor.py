#!/usr/bin/env python3
"""break_monitor.py - tell MIMO to nag you when you have worked too long (Windows).

Watches keyboard and mouse activity on this PC. After `work` minutes of continuous work it
sends an alert to MIMO. The alert stays until you have been away for `break` minutes.
While you keep working through it, it is re-sent every `nag` minutes.

Settings come from three places, later ones win:
  1. built-in defaults
  2. break_monitor.json next to this file (or --config PATH)
  3. command-line options

Transport: USB serial (default, same cable as MIMO) or HTTP (--http HOST, needs the
device token: --token or "token" in the JSON).

Examples:
    python break_monitor.py                              # uses break_monitor.json if present
    python break_monitor.py --work 45 --break 5 --message "Stretch"
    python break_monitor.py --http 192.168.1.50 --token abc123
    python break_monitor.py --dry-run                    # prints what it would send, no device

Requires: pip install pyserial   (only for the serial transport)
Stop with Ctrl+C. The alert, if showing, is cleared on exit.
"""

import argparse
import json
import os
import sys
import time
import urllib.parse
import urllib.request

DEFAULTS = {
    "work": 15.0,          # minutes of continuous work before the first alert
    "break": 3.0,          # minutes away from the PC that count as a break
    "nag": 2.0,            # minutes between repeat alerts while still working (0 = once)
    "message": "TAKE A BREAK",
    "port": None,          # serial port, e.g. COM7; None = auto-detect Espressif boards
    "http": None,          # host for HTTP transport, e.g. 192.168.1.50
    "token": "",           # device token, needed for HTTP
    "poll": 5.0,           # seconds between activity checks
}

ESPRESSIF_VID = 0x303A
CONFIG_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "break_monitor.json")


# ---------- settings ----------

def load_config(path):
    """Reads the JSON file. Missing file = no overrides. Unknown keys are reported."""
    if not path or not os.path.exists(path):
        return {}, []
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    unknown = [k for k in data if k not in DEFAULTS]
    return {k: v for k, v in data.items() if k in DEFAULTS}, unknown


def build_settings(argv=None):
    parser = argparse.ArgumentParser(description="Nag MIMO after too much continuous work.")
    parser.add_argument("--config", default=CONFIG_PATH, help="JSON settings file")
    parser.add_argument("--work", type=float, help="minutes of work before the alert")
    parser.add_argument("--break", dest="brk", type=float, help="minutes away that count as a break")
    parser.add_argument("--nag", type=float, help="minutes between repeats, 0 = once")
    parser.add_argument("--message", help="text to show on MIMO")
    parser.add_argument("--port", help="serial port, e.g. COM7")
    parser.add_argument("--http", metavar="HOST", help="use HTTP to this host instead of serial")
    parser.add_argument("--token", help="device token for HTTP")
    parser.add_argument("--poll", type=float, help="seconds between activity checks")
    parser.add_argument("--dry-run", action="store_true", help="print the messages, send nothing")
    args = parser.parse_args(argv)

    settings = dict(DEFAULTS)
    file_values, unknown = load_config(args.config)
    settings.update(file_values)
    for key in ("work", "brk", "nag", "message", "port", "http", "token", "poll"):
        value = getattr(args, key)
        if value is not None:
            settings["break" if key == "brk" else key] = value
    if unknown:
        print(f"warning: ignoring unknown settings in {args.config}: {', '.join(unknown)}")
    if settings["work"] <= 0 or settings["break"] <= 0 or settings["poll"] <= 0:
        sys.exit("work, break and poll must be above 0")
    if settings["nag"] < 0:
        sys.exit("nag cannot be negative")
    return settings, args.dry_run


# ---------- decision logic (no I/O, so it can be tested) ----------

class Monitor:
    """Turns idle time and the clock into actions. Call step() every poll."""

    def __init__(self, work_s, break_s, nag_s):
        self.work_s = work_s
        self.break_s = break_s
        self.nag_s = nag_s
        self.session_start = None   # when the current stretch of work began
        self.alert_on = False
        self.last_sent = 0.0

    def step(self, idle, now):
        """Returns (action, worked_seconds). action is one of
        "break" (clear the alert), "alert" (send it), "working", "idle", "none"."""
        if idle >= self.break_s:
            action = "break" if self.alert_on else "idle"
            self.alert_on = False
            self.session_start = None
            return action, 0.0
        if self.session_start is None:
            self.session_start = now - idle
        worked = now - self.session_start
        if worked >= self.work_s:
            if not self.alert_on or (self.nag_s > 0 and now - self.last_sent >= self.nag_s):
                self.alert_on = True
                self.last_sent = now
                return "alert", worked
            return "none", worked
        return "working", worked


def fmt(seconds):
    seconds = int(seconds)
    return f"{seconds // 60:02d}:{seconds % 60:02d}"


# ---------- Windows idle time ----------

def idle_seconds():
    """Seconds since the last keyboard or mouse event (Windows API)."""
    import ctypes

    class LASTINPUTINFO(ctypes.Structure):
        _fields_ = [("cbSize", ctypes.c_uint), ("dwTime", ctypes.c_uint)]

    info = LASTINPUTINFO()
    info.cbSize = ctypes.sizeof(LASTINPUTINFO)
    if not ctypes.windll.user32.GetLastInputInfo(ctypes.byref(info)):
        return 0.0
    now = ctypes.windll.kernel32.GetTickCount()
    return ((now - info.dwTime) & 0xFFFFFFFF) / 1000.0


# ---------- transports ----------

class SerialLink:
    """MIMO's USB serial console: "a TEXT" shows the alert, "k" clears it."""

    def __init__(self, port=None):
        self.port = port
        self.ser = None

    def _open(self):
        import serial
        from serial.tools import list_ports

        port = self.port
        if not port:
            for p in list_ports.comports():
                if p.vid == ESPRESSIF_VID or "VID_303A" in (p.hwid or "").upper():
                    port = p.device
                    break
            if not port:
                found = ", ".join(p.device for p in list_ports.comports()) or "none"
                raise RuntimeError(f"no Espressif serial port found (ports: {found}); pass --port")
        self.ser = serial.Serial(port, 115200, timeout=0.3, dsrdtr=False, rtscts=False)
        self.ser.rts = False     # keep the board from resetting when the port opens
        self.ser.dtr = False
        self.port = port
        log(f"serial connected on {port}")

    def send(self, line):
        for _ in range(2):
            try:
                if self.ser is None:
                    self._open()
                self.ser.reset_input_buffer()
                self.ser.write((line + "\n").encode("utf-8"))
                time.sleep(0.2)
                return self.ser.read(2048).decode("utf-8", "replace").strip()
            except Exception as exc:
                log(f"serial error: {exc}")
                try:
                    self.ser.close()
                except Exception:
                    pass
                self.ser = None
                time.sleep(1.0)
        return None

    def alert(self, text):
        return self.send("a " + text)

    def clear(self):
        return self.send("k")


class HttpLink:
    """MIMO's web endpoints. Needs the device token."""

    def __init__(self, host, token):
        self.base = f"http://{host}"
        self.token = token

    def _get(self, path, params):
        params = dict(params, token=self.token)
        url = self.base + path + "?" + urllib.parse.urlencode(params)
        try:
            with urllib.request.urlopen(url, timeout=3) as resp:
                return resp.read().decode("utf-8", "replace")
        except Exception as exc:
            log(f"http error: {exc}")
            return None

    def alert(self, text):
        return self._get("/alert", {"text": text})

    def clear(self):
        return self._get("/clearAlert", {})


class DryLink:
    def alert(self, text):
        log(f"[dry run] alert: {text}")

    def clear(self):
        log("[dry run] clear")


# ---------- output ----------

def log(msg):
    print(f"\r{time.strftime('%H:%M:%S')}  {msg}".ljust(78))


def status(msg):
    print(f"\r{time.strftime('%H:%M:%S')}  {msg}".ljust(78), end="", flush=True)


# ---------- main loop ----------

def make_link(settings, dry_run):
    if dry_run:
        return DryLink()
    if settings["http"]:
        if not settings["token"]:
            sys.exit("HTTP needs the device token: --token or \"token\" in break_monitor.json")
        return HttpLink(settings["http"], settings["token"])
    return SerialLink(settings["port"])


def main(argv=None):
    settings, dry_run = build_settings(argv)
    if sys.platform != "win32" and not dry_run:
        sys.exit("This monitor reads the Windows idle timer. Use --dry-run elsewhere.")

    link = make_link(settings, dry_run)
    monitor = Monitor(settings["work"] * 60, settings["break"] * 60, settings["nag"] * 60)
    idle_fn = idle_seconds if sys.platform == "win32" else (lambda: 0.0)

    log(f"watching: alert after {settings['work']:g} min of work, cleared after "
        f"{settings['break']:g} min away, message \"{settings['message']}\"")
    try:
        while True:
            action, worked = monitor.step(idle_fn(), time.time())
            if action == "break":
                link.clear()
                log("break taken - alert cleared, work timer reset")
            elif action == "idle":
                status(f"away from the PC")
            elif action == "alert":
                link.alert(settings["message"])
                log(f"{fmt(worked)} of work - alert sent")
            elif action == "working":
                status(f"working {fmt(worked)} / {fmt(monitor.work_s)}")
            else:
                status(f"OVERDUE {fmt(worked)} - alert showing")
            time.sleep(settings["poll"])
    except KeyboardInterrupt:
        print()
        if monitor.alert_on:
            link.clear()
            log("alert cleared")
        log("stopped")


if __name__ == "__main__":
    main()
