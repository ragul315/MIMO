"""Tests for break_monitor.py decision logic and settings. Run: python test_break_monitor.py"""

import json
import os
import tempfile
import unittest

import break_monitor as bm


class MonitorTests(unittest.TestCase):
    def setUp(self):
        # 15 min work, 3 min break, repeat every 2 min
        self.m = bm.Monitor(work_s=900, break_s=180, nag_s=120)

    def test_working_before_limit(self):
        action, worked = self.m.step(idle=0, now=1000)
        self.assertEqual(action, "working")
        action, worked = self.m.step(idle=0, now=1000 + 600)
        self.assertEqual(action, "working")
        self.assertAlmostEqual(worked, 600)

    def test_alert_at_limit_then_repeat(self):
        self.m.step(idle=0, now=0)
        action, _ = self.m.step(idle=0, now=900)
        self.assertEqual(action, "alert")
        self.assertEqual(self.m.step(idle=0, now=960)[0], "none")     # not yet repeat time
        self.assertEqual(self.m.step(idle=0, now=1020)[0], "alert")   # 2 min after the last one

    def test_short_pause_counts_as_work(self):
        self.m.step(idle=0, now=0)
        action, worked = self.m.step(idle=120, now=600)               # 2 min away < 3 min
        self.assertEqual(action, "working")                           # still counts as work
        self.assertAlmostEqual(worked, 600)                           # the session did not restart

    def test_break_clears_alert_and_resets_timer(self):
        self.m.step(idle=0, now=0)
        self.m.step(idle=0, now=900)                                  # alert on
        action, _ = self.m.step(idle=180, now=1100)                   # 3 min away
        self.assertEqual(action, "break")
        self.assertFalse(self.m.alert_on)
        action, worked = self.m.step(idle=0, now=1200)                # back to work
        self.assertEqual(action, "working")
        self.assertAlmostEqual(worked, 0)

    def test_idle_without_alert_is_idle(self):
        self.m.step(idle=0, now=0)
        self.assertEqual(self.m.step(idle=200, now=100)[0], "idle")

    def test_zero_nag_alerts_once(self):
        m = bm.Monitor(work_s=10, break_s=100, nag_s=0)
        m.step(idle=0, now=0)
        self.assertEqual(m.step(idle=0, now=10)[0], "alert")
        self.assertEqual(m.step(idle=0, now=5000)[0], "none")


class SettingsTests(unittest.TestCase):
    def test_defaults_when_no_file(self):
        settings, dry = bm.build_settings(["--config", os.path.join(tempfile.gettempdir(), "missing.json")])
        self.assertEqual(settings["work"], 15.0)
        self.assertEqual(settings["break"], 3.0)
        self.assertEqual(settings["message"], "TAKE A BREAK")
        self.assertFalse(dry)

    def test_file_then_command_line_wins(self):
        with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False, encoding="utf-8") as f:
            json.dump({"work": 45, "message": "Stretch", "bogus": 1}, f)
            path = f.name
        try:
            settings, _ = bm.build_settings(["--config", path, "--message", "Walk"])
            self.assertEqual(settings["work"], 45)
            self.assertEqual(settings["message"], "Walk")
        finally:
            os.remove(path)

    def test_rejects_zero_work(self):
        with self.assertRaises(SystemExit):
            bm.build_settings(["--config", "nope.json", "--work", "0"])

    def test_dry_run_flag(self):
        _, dry = bm.build_settings(["--config", "nope.json", "--dry-run"])
        self.assertTrue(dry)


if __name__ == "__main__":
    unittest.main()
