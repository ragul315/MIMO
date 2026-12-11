#!/usr/bin/env python3
"""serial_visualizer.py - a live text dashboard of MIMO's state, from its "EV" serial events.

MIMO prints lines such as:
    EV STATE listening
    EV MOOD happy
    EV HEARD what is the time
    EV REPLY It is ten past three.
The dashboard reads those lines and shows the current state, mood, focus countdown,
alert and the last exchange. Other lines are ignored.

Usage:
    python serial_visualizer.py --port COM7            # live from the device
    python serial_visualizer.py --file session.log     # replay a saved log (or - for stdin)
    python serial_visualizer.py --port COM7 --log out.log   # also save the raw lines

Requires: pip install pyserial   (only for --port)
"""

import argparse
import sys
import time

FACES = {
    "neutral": "(  o  o  )",
    "happy": "(  ^  ^  )",
    "sad": "(  T  T  )",
    "surprised": "(  O  O  )",
    "thinking": "(  -  -  ) ?",
    "sleepy": "(  -  -  ) z",
}


def parse_event(line):
    """'EV KEY value' -> (KEY, value). Anything else -> None."""
    line = line.strip()
    if not line.startswith("EV "):
        return None
    parts = line.split(" ", 2)
    if len(parts) < 2:
        return None
    key = parts[1].upper()
    value = parts[2] if len(parts) == 3 else ""
    return key, value


def new_state():
    return {
        "state": "starting", "mood": "neutral", "volume": "?", "focus": "",
        "alert": "", "alarm": "", "heard": "", "reply": "", "status": "",
        "reminder": "", "errors": [],
    }


def apply_event(state, key, value):
    if key == "STATE":
        state["state"] = value
    elif key == "MOOD":
        state["mood"] = value if value in FACES else "neutral"
    elif key == "VOLUME":
        state["volume"] = value
    elif key == "FOCUS":
        state["focus"] = {"start": "running", "stop": "", "done": "done - break time"}.get(value, value)
    elif key == "ALERT":
        state["alert"] = "" if value == "clear" else value
    elif key == "ALARM":
        state["alarm"] = value
    elif key == "HEARD":
        state["heard"] = value
    elif key == "REPLY":
        state["reply"] = value
    elif key == "STATUS":
        state["status"] = value
    elif key == "REMINDER":
        state["reminder"] = value
    elif key == "ERROR":
        state["errors"] = (state["errors"] + [value])[-3:]
    return state


def render(state):
    lines = [
        "MIMO",
        "-" * 40,
        f"state    {state['state']}",
        f"mood     {FACES.get(state['mood'], FACES['neutral'])}  {state['mood']}",
        f"volume   {state['volume']}",
    ]
    if state["focus"]:
        lines.append(f"focus    {state['focus']}")
    if state["alert"]:
        lines.append(f"ALERT    {state['alert']}")
    if state["alarm"]:
        lines.append(f"alarm    {state['alarm']}")
    if state["reminder"]:
        lines.append(f"reminder {state['reminder']}")
    if state["heard"]:
        lines.append(f"heard    {state['heard']}")
    if state["reply"]:
        lines.append(f"reply    {state['reply']}")
    if state["status"]:
        lines.append(f"status   {state['status']}")
    for err in state["errors"]:
        lines.append(f"ERROR    {err}")
    return "\n".join(lines)


def read_lines(args):
    if args.file:
        handle = sys.stdin if args.file == "-" else open(args.file, encoding="utf-8", errors="replace")
        for line in handle:
            yield line
        return
    import serial
    ser = serial.Serial(args.port, 115200, timeout=0.5)
    ser.dtr = False
    ser.rts = False
    try:
        while True:
            raw = ser.readline()
            if raw:
                yield raw.decode("utf-8", "replace")
    finally:
        ser.close()


def main(argv=None):
    ap = argparse.ArgumentParser(description="Live text dashboard for MIMO's serial events.")
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--port", help="serial port, e.g. COM7")
    src.add_argument("--file", help="replay a log file, or - for stdin")
    ap.add_argument("--log", help="also save every raw line to this file")
    ap.add_argument("--quiet", action="store_true", help="print a line per event instead of a dashboard")
    args = ap.parse_args(argv)

    state = new_state()
    log = open(args.log, "a", encoding="utf-8") if args.log else None
    last_draw = 0.0
    try:
        for line in read_lines(args):
            if log:
                log.write(line if line.endswith("\n") else line + "\n")
            event = parse_event(line)
            if not event:
                continue
            key, value = event
            apply_event(state, key, value)
            if args.quiet:
                print(f"{key:<9} {value}")
                continue
            now = time.time()
            if now - last_draw >= 0.2 or args.file:
                last_draw = now
                print("\033[2J\033[H" + render(state), flush=True)
        if not args.quiet and args.file:
            print(render(state))
    except KeyboardInterrupt:
        print()
    finally:
        if log:
            log.close()


if __name__ == "__main__":
    main()
