#!/usr/bin/env python3
"""upload_clips.py - send WAV clips to MIMO's flash (over Wi-Fi), so no firmware rebuild is needed.

Each clip must be a WAV file: 16-bit mono PCM at 24000 Hz, which is what the device plays.
The name becomes /clips/<name>.wav on the device (letters, digits, "_" and "-" only).
Clips are sent as multipart/form-data, which the device's web server needs for uploads.

Usage:
    python upload_clips.py --http 192.168.1.50 --token TOKEN clips/offline_en.wav
    python upload_clips.py --http 192.168.1.50 --token TOKEN --check clips/*.wav   # check only

The device token is printed on the serial console at boot.
"""

import argparse
import os
import re
import struct
import sys
import urllib.parse
import urllib.request
import uuid

RATE = 24000
NAME_RE = re.compile(r"^[a-z0-9_-]{1,24}$")


def check_wav(data):
    """Returns (ok, message) for a WAV file's bytes."""
    if len(data) < 44 or data[0:4] != b"RIFF" or data[8:12] != b"WAVE":
        return False, "not a WAV file"
    if data[12:16] != b"fmt " or data[36:40] != b"data":
        return False, "unexpected WAV layout (need a plain 44-byte header)"
    fmt, channels, rate = struct.unpack("<HHI", data[20:28])
    bits = struct.unpack("<H", data[34:36])[0]
    if fmt != 1:
        return False, "not PCM"
    if channels != 1:
        return False, f"{channels} channels, need mono"
    if bits != 16:
        return False, f"{bits}-bit, need 16-bit"
    if rate != RATE:
        return False, f"{rate} Hz, need {RATE} Hz"
    return True, f"{(len(data) - 44) / 2 / RATE:.1f} s"


def clip_name(path):
    name = os.path.splitext(os.path.basename(path))[0].lower()
    return name if NAME_RE.match(name) else None


def build_multipart(data, filename):
    boundary = uuid.uuid4().hex
    head = (f"--{boundary}\r\n"
            f"Content-Disposition: form-data; name=\"file\"; filename=\"{filename}\"\r\n"
            f"Content-Type: audio/wav\r\n\r\n").encode()
    tail = f"\r\n--{boundary}--\r\n".encode()
    return head + data + tail, f"multipart/form-data; boundary={boundary}"


def upload(host, token, name, data):
    body, ctype = build_multipart(data, name + ".wav")
    url = f"http://{host}/clip?" + urllib.parse.urlencode({"name": name, "token": token})
    req = urllib.request.Request(url, data=body, method="POST", headers={"Content-Type": ctype})
    with urllib.request.urlopen(req, timeout=30) as resp:
        return resp.read().decode("utf-8", "replace")


def main(argv=None):
    ap = argparse.ArgumentParser(description="Upload WAV clips to MIMO.")
    ap.add_argument("files", nargs="+", help="WAV files to upload")
    ap.add_argument("--http", help="device address, e.g. 192.168.1.50")
    ap.add_argument("--token", default="", help="device token from the serial console")
    ap.add_argument("--check", action="store_true", help="only check the files, send nothing")
    args = ap.parse_args(argv)

    failed = 0
    for path in args.files:
        name = clip_name(path)
        if not name:
            print(f"SKIP {path}: name must be letters, digits, _ or - (max 24)")
            failed += 1
            continue
        with open(path, "rb") as f:
            data = f.read()
        ok, msg = check_wav(data)
        if not ok:
            print(f"SKIP {path}: {msg}")
            failed += 1
            continue
        if args.check or not args.http:
            print(f"OK   {path} -> /clips/{name}.wav ({msg})")
            continue
        try:
            reply = upload(args.http, args.token, name, data)
            print(f"SENT {path} -> /clips/{name}.wav ({msg}): {reply}")
        except Exception as exc:
            print(f"FAIL {path}: {exc}")
            failed += 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
