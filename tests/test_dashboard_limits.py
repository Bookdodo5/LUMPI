"""The dashboard's limits must match the nest's (config/settings.h room::)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


class DashboardLimits(unittest.TestCase):
    def test_limits_match_firmware(self):
        room = re.search(r"namespace room \{(.*?)\n\}", (ROOT / "config/settings.h").read_text(), re.S).group(1)
        app = (ROOT / "dashboard/v7/app.js").read_text()
        for firmware, dashboard in [("dark_lux", "DARK_LUX"), ("bright_lux", "BRIGHT_LUX"),
                                    ("teacher_margin_cm", "TEACHER_NEAR_CM")]:
            want = float(re.search(rf"{firmware}\s*=\s*([\d.]+)f?", room).group(1))
            got = float(re.search(rf"const {dashboard}\s*=\s*([\d.]+)", app).group(1))
            self.assertEqual(want, got, dashboard)


if __name__ == "__main__":
    unittest.main()
