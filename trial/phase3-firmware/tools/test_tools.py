"""Tests for serial_visualizer.py and upload_clips.py. Run: python test_tools.py"""

import struct
import unittest

import serial_visualizer as sv
import upload_clips as uc


def make_wav(rate=24000, channels=1, bits=16, samples=2400):
    data = b"\x00\x00" * samples
    header = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
    header += b"fmt " + struct.pack("<IHHIIHH", 16, 1, channels, rate, rate * channels * bits // 8,
                                   channels * bits // 8, bits)
    header += b"data" + struct.pack("<I", len(data))
    return header + data


class VisualizerTests(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(sv.parse_event("EV STATE listening\r\n"), ("STATE", "listening"))
        self.assertEqual(sv.parse_event("EV REPLY It is ten past three."), ("REPLY", "It is ten past three."))
        self.assertEqual(sv.parse_event("EV ALERT clear"), ("ALERT", "clear"))
        self.assertIsNone(sv.parse_event("> help output"))
        self.assertIsNone(sv.parse_event("MIMO 3.0.0 ready"))

    def test_state_updates(self):
        st = sv.new_state()
        sv.apply_event(st, "STATE", "thinking")
        sv.apply_event(st, "MOOD", "happy")
        sv.apply_event(st, "ALERT", "Stretch now")
        self.assertEqual(st["state"], "thinking")
        self.assertEqual(st["mood"], "happy")
        self.assertEqual(st["alert"], "Stretch now")
        sv.apply_event(st, "ALERT", "clear")
        self.assertEqual(st["alert"], "")
        sv.apply_event(st, "MOOD", "unknown-mood")
        self.assertEqual(st["mood"], "neutral")

    def test_render_shows_face_and_alert(self):
        st = sv.new_state()
        sv.apply_event(st, "MOOD", "sad")
        sv.apply_event(st, "ALERT", "Take a break")
        text = sv.render(st)
        self.assertIn("(  T  T  )", text)
        self.assertIn("ALERT    Take a break", text)


class UploadTests(unittest.TestCase):
    def test_valid_clip(self):
        ok, msg = uc.check_wav(make_wav())
        self.assertTrue(ok)
        self.assertIn("0.1 s", msg)

    def test_rejects_wrong_format(self):
        self.assertFalse(uc.check_wav(make_wav(rate=16000))[0])
        self.assertFalse(uc.check_wav(make_wav(channels=2))[0])
        self.assertFalse(uc.check_wav(make_wav(bits=8))[0])
        self.assertFalse(uc.check_wav(b"not a wav file at all, padded to length..")[0])

    def test_clip_names(self):
        self.assertEqual(uc.clip_name("clips/Offline_EN.wav"), "offline_en")
        self.assertIsNone(uc.clip_name("clips/has space.wav"))
        self.assertIsNone(uc.clip_name("clips/" + "a" * 30 + ".wav"))

    def test_multipart_contains_file(self):
        body, ctype = uc.build_multipart(b"DATA", "x.wav")
        self.assertIn("multipart/form-data; boundary=", ctype)
        self.assertIn(b'name="file"; filename="x.wav"', body)
        self.assertIn(b"DATA", body)


if __name__ == "__main__":
    unittest.main()
