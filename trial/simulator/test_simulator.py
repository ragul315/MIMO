"""Tests for the PC simulator's device logic (no window, no sound, no network).
Run: python test_simulator.py
"""

import os
import tempfile
import unittest

import device_core as dc
import pc_hardware as hw


def make_device(cloud=None, audio=None, clock=None, path=None):
    events = []
    clock = clock or hw.FakeClock(ms=0, minute=8 * 60, day=5)
    audio = audio or hw.NullAudio()
    cloud = cloud or hw.FakeCloud()
    store = dc.Store.load(path or os.path.join(tempfile.mkdtemp(), "state.json"))
    dev = dc.Device(store, clock, audio, cloud, emit=events.append, spawn=lambda fn, *a: fn(*a))
    return dev, clock, audio, cloud, events


class CommandTests(unittest.TestCase):
    def test_parser_matches_firmware_rules(self):
        c = dc.parse_command("a take a break now")
        self.assertEqual((c.type, c.text), ("alert", "take a break now"))
        self.assertEqual(dc.parse_command("a").type, "unknown")
        self.assertEqual(dc.parse_command("k").type, "clear_alert")
        self.assertEqual(dc.parse_command("focus").num, dc.FOCUS_DEFAULT_MIN)
        self.assertEqual(dc.parse_command("focus 25").num, 25)
        self.assertEqual(dc.parse_command("focus 0").type, "unknown")
        self.assertEqual(dc.parse_command("remind 19:30 call mum").minute, 19 * 60 + 30)
        self.assertEqual(dc.parse_command("remind 25:00 x").type, "unknown")
        self.assertEqual(dc.parse_command("alarm off").type, "alarm_off")
        self.assertEqual(dc.parse_command("vol 7").num, 7)
        self.assertEqual(dc.parse_command("eyes 5").type, "unknown")
        self.assertEqual(dc.parse_command("banana").type, "unknown")
        self.assertIsNone(dc.parse_command("   "))

    def test_time_parsing(self):
        self.assertEqual(dc.parse_hhmm("7:05"), 425)
        self.assertEqual(dc.parse_hhmm("23:59"), 1439)
        self.assertIsNone(dc.parse_hhmm("24:00"))
        self.assertIsNone(dc.parse_hhmm("1230"))
        self.assertEqual(dc.format_hhmm(425), "07:05")


class ReminderAndTimerTests(unittest.TestCase):
    def test_reminder_fires_once_a_day_and_is_spoken(self):
        dev, clock, audio, cloud, events = make_device()
        self.assertIn("reminder 1 saved", dev.run_line("remind 08:01 drink water"))
        clock.minute = 8 * 60 + 1
        dev.schedule(clock.ms())
        self.assertIn("EV REMINDER drink water", events)
        self.assertIn(("pcm", len(b"\x00\x00" * 100)), audio.calls)
        events.clear()
        dev.schedule(clock.ms())          # same minute, same day: no second fire
        self.assertNotIn("EV REMINDER drink water", events)

    def test_reminders_full_and_delete(self):
        dev, *_ = make_device()
        for i in range(5):
            dev.run_line(f"remind 0{i}:00 r{i}")
        self.assertEqual(dev.run_line("remind 09:00 extra"), "reminders full (5)")
        self.assertEqual(dev.run_line("del 2"), "reminder 2 removed")
        self.assertIn("reminder 2 saved", dev.run_line("remind 09:00 back"))

    def test_alarm_rings_with_tone(self):
        dev, clock, audio, *_ = make_device()
        dev.run_line("alarm 08:00")
        dev.schedule(clock.ms())
        self.assertIn(("tone", "alarm", dc.ALARM_DURATION_MS), audio.calls)

    def test_focus_timer_finishes_and_says_so(self):
        dev, clock, audio, cloud, events = make_device()
        dev.run_line("focus 1")
        clock.advance(59_000)
        dev.schedule(clock.ms())
        self.assertNotIn("EV FOCUS done", events)
        clock.advance(1_000)
        dev.schedule(clock.ms())
        self.assertIn("EV FOCUS done", events)
        self.assertIn(("tone", "chime", 900), audio.calls)
        self.assertIsNone(dev.focus_end)

    def test_focus_frame_shows_countdown(self):
        dev, clock, *_ = make_device()
        dev.run_line("focus 2")
        scr = dev.frame(clock.ms())
        self.assertTrue(any(t[2].startswith("Focus 02:00") for t in scr.texts))


class TimerTests(unittest.TestCase):
    def test_timer_pings_when_time_is_up(self):
        dev, clock, audio, cloud, events = make_device()
        self.assertEqual(dev.run_line("timer 2"), "timer 2 s started")
        clock.advance(1_000)
        dev.schedule(clock.ms())
        self.assertNotIn("EV TIMER done", events)
        clock.advance(1_000)
        dev.schedule(clock.ms())
        self.assertIn("EV TIMER done", events)
        self.assertIn(("tone", "chime", 900), audio.calls)
        self.assertIsNone(dev.timer_end)

    def test_timer_from_speech_reply_is_started(self):
        cloud = hw.FakeCloud(reply=("Sure, starting a 10-second timer.", "neutral", "timer 10"))
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        dev._handle_utterance("set a timer for 10 seconds")
        self.assertIsNotNone(dev.timer_end)
        self.assertIn("EV COMMAND timer 10 -> timer 10 s started", events)

    def test_disallowed_command_from_reply_is_ignored(self):
        cloud = hw.FakeCloud(reply=("Hi.", "neutral", "reboot now"))
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        dev._handle_utterance("hello")
        self.assertIsNone(dev.timer_end)
        self.assertFalse(any(e.startswith("EV COMMAND") for e in events))


def mic_ms(loud, ms, rate=dc.MIC_RATE):
    """A 16-bit mono block: loud speech level, or silence."""
    import struct
    n = rate * ms // 1000
    v = 5000 if loud else 0
    return b"".join(struct.pack("<h", v if i % 2 == 0 else -v) for i in range(n))


def say(dev, clock, words_ms, quiet_ms=800):
    """Feeds speech then quiet to the device, 100 ms at a time, like the PC microphone does."""
    for _ in range(words_ms // 100):
        dev.feed_audio(mic_ms(True, 100), dc.MIC_RATE)
        clock.advance(100)
    for _ in range(quiet_ms // 100):
        dev.feed_audio(mic_ms(False, 100), dc.MIC_RATE)
        clock.advance(100)


class WakeWordTests(unittest.TestCase):
    def test_wake_word_with_a_question_goes_to_the_cloud(self):
        cloud = hw.FakeCloud(heard="MIMO what time is it", reply=("Ten past eight.", "happy"))
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        say(dev, clock, 1500)
        self.assertIn("EV WAKE heard", events)
        self.assertEqual(cloud.thought[0][1], "what time is it")
        self.assertIn("EV REPLY Ten past eight.", events)

    def test_speech_without_the_wake_word_is_ignored(self):
        cloud = hw.FakeCloud(heard="good morning everyone")
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        say(dev, clock, 1500)
        self.assertEqual(cloud.thought, [])
        self.assertNotIn("EV WAKE heard", events)

    def test_wake_word_alone_then_the_command(self):
        cloud = hw.FakeCloud(heard="MIMO")
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        say(dev, clock, 800)                       # "MIMO"
        self.assertEqual(dev.cap, "command")
        cloud.heard = "set a timer"                # the next thing said is the command
        say(dev, clock, 1200)
        self.assertEqual(cloud.thought[0][1], "set a timer")

    def test_listening_for_a_command_beeps_at_start_and_end(self):
        cloud = hw.FakeCloud(heard="MIMO")
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        say(dev, clock, 800)                       # "MIMO" alone opens the command window
        self.assertIn(("tone", "listen_start", 120), audio.calls)
        clock.advance(dc.COMMAND_WAIT_MS + 100)
        dev.feed_audio(mic_ms(False, 100), dc.MIC_RATE)   # nothing said: the window closes
        self.assertIn(("tone", "listen_end", 120), audio.calls)

    def test_space_talk_sends_what_was_said_without_wake_word(self):
        cloud = hw.FakeCloud(heard="good morning")
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        dev.talk_down()
        for _ in range(5):                         # 500 ms spoken while Space is held
            dev.feed_audio(mic_ms(True, 100), dc.MIC_RATE)
            clock.advance(100)
        dev.talk_up()
        self.assertEqual(cloud.thought[0][1], "good morning")
        self.assertNotIn("EV WAKE heard", events)

    def test_listen_off_stops_listening(self):
        cloud = hw.FakeCloud(heard="MIMO hello")
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        self.assertEqual(dev.run_line("listen off"), "listening off")
        say(dev, clock, 1500)
        self.assertEqual(cloud.thought, [])
        self.assertEqual(dev.run_line("listen on"), "listening for MIMO")

    def test_mic_is_ignored_while_the_device_speaks(self):
        cloud = hw.FakeCloud(heard="MIMO hello")
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        dev._tone("chime", 3000)                   # the speaker is busy for about 3 s
        say(dev, clock, 1500)
        self.assertEqual(cloud.thought, [])

    def test_timer_and_listen_are_in_help(self):
        dev_help = make_device()[0].help_text()
        self.assertIn("timer", dev_help)
        self.assertIn("listen", dev_help)


class AlertAndVolumeTests(unittest.TestCase):
    def test_alert_shows_until_cleared(self):
        dev, clock, audio, cloud, events = make_device()
        self.assertEqual(dev.run_line("a Stretch your legs"), "alert on")
        scr = dev.frame(clock.ms())
        self.assertTrue(any(t[2] == "TAKE A BREAK" for t in scr.texts))
        self.assertIn("EV ALERT Stretch your legs", events)
        self.assertEqual(dev.run_line("k"), "alert cleared")
        self.assertIsNone(dev.alert)

    def test_volume_buttons_and_persistence(self):
        dev, clock, audio, cloud, events = make_device()
        start = dev.store.volume
        dev.set_buttons(True, False)
        dev.tick()
        clock.advance(30)
        dev.tick()
        clock.advance(30)
        dev.set_buttons(False, False)
        dev.tick()
        clock.advance(30)
        dev.tick()
        self.assertEqual(dev.store.volume, min(start + 1, dc.VOLUME_MAX))
        self.assertIn("EV VOLUME " + str(dev.store.volume), events)
        self.assertEqual(audio.volume, dev.store.volume)

    def test_both_buttons_do_not_change_volume(self):
        dev, clock, audio, cloud, events = make_device()
        start = dev.store.volume
        dev.set_buttons(True, True)
        for _ in range(10):
            clock.advance(30)
            dev.tick()
        dev.set_buttons(False, False)
        for _ in range(4):
            clock.advance(30)
            dev.tick()
        self.assertEqual(dev.store.volume, start)


class TalkTests(unittest.TestCase):
    def test_wake_word_sends_text_to_cloud_and_speaks_reply(self):
        cloud = hw.FakeCloud(heard="MIMO how is the weather", reply=("It is a fine day.", "happy"))
        audio = hw.NullAudio()
        dev, clock, audio, cloud, events = make_device(cloud=cloud, audio=audio)
        say(dev, clock, 1500)
        self.assertEqual(cloud.thought[0][1], "how is the weather")
        self.assertIn("EV REPLY It is a fine day.", events)
        self.assertIn(("pcm", len(b"\x00\x00" * 100)), audio.calls)
        self.assertEqual(dev.state, "idle")
        self.assertEqual(dev.mood, dc.MOOD_HAPPY)

    def test_history_is_kept_then_reset_after_three_minutes(self):
        cloud = hw.FakeCloud()
        dev, clock, audio, cloud, events = make_device(cloud=cloud)
        dev._handle_utterance("one")
        clock.advance(10_000)
        dev._handle_utterance("two")
        self.assertEqual(len(cloud.thought[1][0]), 2)
        clock.advance(dc.RESET_AFTER_MS + 1)
        dev._handle_utterance("three")
        self.assertEqual(cloud.thought[2][0], [])

    def test_offline_plays_the_clip(self):
        dev, clock, audio, cloud, events = make_device(cloud=hw.FakeCloud(online=False))
        dev._handle_utterance("hello")
        self.assertIn(("clip", "offline_en"), audio.calls)
        self.assertEqual(dev.state, "idle")

    def test_empty_speech_is_ignored(self):
        dev, clock, audio, cloud, events = make_device()
        dev._handle_utterance("   ")
        self.assertEqual(cloud.thought, [])
        self.assertEqual(dev.footer, "Didn't catch that")


class StreamingSpeechTests(unittest.TestCase):
    def test_sse_parser_keeps_odd_bytes_across_parts(self):
        import base64
        import json
        def event(data):
            body = {"candidates": [{"content": {"parts": [{"inlineData": {
                "mimeType": "audio/l16; rate=24000; channels=1",
                "data": base64.b64encode(data).decode()}}]}}]}
            return "data: " + json.dumps(body)
        lines = [event(b"\x01\x02\x03"), event(b"\x04\x05\x06\x07"), "", "data: not json"]
        pieces = list(hw.sse_audio(lines))
        self.assertTrue(all(len(p) % 2 == 0 for p in pieces))
        self.assertEqual(b"".join(pieces), b"\x01\x02\x03\x04\x05\x06")   # the last odd byte waits

    def test_speech_plays_as_pieces_arrive(self):
        class Streamy(hw.FakeCloud):
            def speech_stream(self, text):
                for _ in range(3):
                    yield b"\x00\x00" * 50
        dev, clock, audio, cloud, events = make_device(cloud=Streamy())
        dev._speak_now("hello")
        self.assertIn(("pcm", 300), audio.calls)
        self.assertTrue(any(e.startswith("EV DEBUG") and "first speech audio" in e for e in events))

    def test_no_audio_falls_back_to_chime(self):
        class Silent(hw.FakeCloud):
            def speech_stream(self, text):
                return iter(())
        dev, clock, audio, cloud, events = make_device(cloud=Silent())
        dev._speak_now("hello")
        self.assertIn(("tone", "chime", 800), audio.calls)


class RobotVoiceTests(unittest.TestCase):
    def test_robot_voice_keeps_length_and_changes_sound(self):
        import struct
        pcm = b"".join(struct.pack("<h", 8000) for _ in range(480))
        out, phase = dc.robot_pcm(pcm, 0)
        self.assertEqual(len(out), len(pcm))
        self.assertEqual(phase, 480)
        self.assertNotEqual(out, pcm)

    def test_robot_phase_is_continuous_across_pieces(self):
        import struct
        pcm = b"".join(struct.pack("<h", 8000) for _ in range(200))
        whole, _ = dc.robot_pcm(pcm + pcm, 0)
        first, p = dc.robot_pcm(pcm, 0)
        second, _ = dc.robot_pcm(pcm, p)
        self.assertEqual(whole, first + second)


class ScreenTests(unittest.TestCase):
    def test_round_rect_has_rounded_corners(self):
        s = dc.Screen()
        s.fill_round_rect(10, 10, 12, 12, 4, 1)
        self.assertEqual(s.px[10 * 128 + 10], 0)     # corner pixel left empty
        self.assertEqual(s.px[16 * 128 + 16], 1)     # middle filled

    def test_eyes_are_drawn_and_blink_over_time(self):
        dev, clock, *_ = make_device()
        white_counts = []
        for _ in range(1500):                         # about a minute at 40 ms per frame
            clock.advance(40)
            scr = dev.frame(clock.ms())
            white_counts.append(sum(scr.px))
        self.assertGreater(max(white_counts), 0)
        self.assertLess(min(white_counts), max(white_counts) * 0.6)   # eyes close during a blink

    def test_eye_geometry_stays_on_screen(self):
        for style in range(dc.STYLE_COUNT):
            for side in (-1, 1):
                x, y, w, h, r = dc.eye_body(side, 1.3, style)
                self.assertTrue(0 <= x and x + w <= 128 and 0 <= y and y + h <= 64)
                for lx in (-1, 0, 1):
                    for ly in (-1, 0, 1):
                        p = dc.pupil_rect((x, y, w, h, r), style, lx, ly)
                        if p:
                            self.assertTrue(x <= p[0] and p[0] + p[2] <= x + w)
                            self.assertTrue(y <= p[1] and p[1] + p[3] <= y + h)

    def test_lcg_matches_firmware_sequence(self):
        g = dc.Lcg(1)
        # lcgNext: s = s*1664525 + 1013904223 (mod 2^32)
        self.assertEqual(g.next(), (1 * 1664525 + 1013904223) & 0xFFFFFFFF)


class StoreTests(unittest.TestCase):
    def test_round_trip(self):
        path = os.path.join(tempfile.mkdtemp(), "s.json")
        s = dc.Store.load(path)
        s.volume = 3
        s.reminders[0] = {"minute": 480, "active": 1, "text": "x", "last_day": -1}
        s.save()
        again = dc.Store.load(path)
        self.assertEqual(again.volume, 3)
        self.assertEqual(again.reminders[0]["text"], "x")
        self.assertEqual(again.token, s.token)


class AudioMathTests(unittest.TestCase):
    def test_tone_length_and_gain(self):
        pcm = hw.tone_pcm("chime", 500, 0.5)
        self.assertEqual(len(pcm), 500 * dc.TTS_RATE // 1000 * 2)
        import struct
        peak = max(abs(struct.unpack_from("<h", pcm, i)[0]) for i in range(0, len(pcm), 2))
        self.assertLessEqual(peak, 4500)

    def test_wav_header(self):
        data = hw.wav_bytes(b"\x00\x00" * 10)
        self.assertEqual(data[:4], b"RIFF")
        self.assertEqual(len(data), 44 + 20)


if __name__ == "__main__":
    unittest.main()
