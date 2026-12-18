"""The layout is configuration, not a duplicate screen registry."""
import re
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


class LayoutInventoryTests(unittest.TestCase):
    def test_default_inventory(self):
        lines = (ROOT / "config/layout_default.txt").read_text().splitlines()
        fields = dict(tuple(part.strip() for part in line.split("=", 1))
                      for line in lines if line.strip() and not line.startswith("#"))
        self.assertNotIn("available-home-targets", fields)
        self.assertNotIn("available-screens", fields)
        source = (ROOT / "src/layout_config.cpp").read_text()
        compiled = re.search(r"const char\* const targets\[\]=\{(.*?)\};", source, re.S)
        self.assertIsNotNone(compiled)
        targets = re.findall(r'"([^"]+)"', compiled.group(1))
        self.assertEqual(len(targets), len(set(targets)))
        for key in ("home.swipe_left", "home.swipe_right", "home.power"):
            self.assertNotIn(key, fields)
            stack = [name.strip() for name in fields[key + ".stack"].split(",")]
            self.assertTrue(0 < len(stack) <= 16 and len(stack) == len(set(stack)))
            self.assertTrue(set(stack) <= set(targets) - {"none"})
        self.assertEqual(fields["shortcuts.grid"], "4x4")
        self.assertEqual(fields["home.swipe_left.stack"], "shortcuts, time")
        self.assertEqual(fields["home.power.stack"], "wifi_radio, gps, lora, bluetooth, nfc")


if __name__ == "__main__":
    unittest.main()
