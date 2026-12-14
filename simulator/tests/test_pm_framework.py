"""Exercise the isolated SDK path without requiring Docker or a network."""
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import pm_framework


class PowerFramework(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.stock = root / "stock"
        self.target = Path("tools/sdk/esp32s3")
        self.override = root / "sdk"
        self.cache = root / "cache"
        self.header = Path("qio_qspi/include/sdkconfig.h")
        for path in (self.stock / self.target / "bin/bootloader.bin",
                     self.stock / self.target / "lib/stock-only.a",
                     self.stock / self.target / self.header,
                     self.override / self.header,
                     self.override / "lib/libesp_pm.a",
                     self.override / "qio_qspi/libfreertos.a",
                     self.override / "qio_qspi/libesp_system.a",
                     self.override / "ld/memory.ld",
                     self.override / "include/esp_pm/include/esp_pm.h"):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("stock")
        (self.stock / "package.json").write_text('{"version":"3.20017.241212+sha.dcc1105b"}')
        (self.override / self.header).write_text(
            "#define CONFIG_IDF_TARGET_ESP32S3 1\n#define CONFIG_PM_ENABLE 1\n"
            "#define CONFIG_FREERTOS_USE_TICKLESS_IDLE 1\n#define CONFIG_FREERTOS_HZ 1000\n")

    def prepare(self):
        return pm_framework.prepare(self.stock, self.cache, ROOT / "scripts/pm_sdk", self.override)

    def test_private_sdk(self):
        core = self.prepare()
        self.assertEqual(core, self.prepare())
        self.assertTrue((core / self.target / "bin/bootloader.bin").exists())
        self.assertFalse((core / self.target / "lib/stock-only.a").exists())
        self.assertEqual((self.stock / self.target / self.header).read_text(), "stock")
        (core / self.target / self.header).write_text("invalid")
        with self.assertRaises(RuntimeError):
            self.prepare()

    def test_reject_missing_tickless(self):
        header = self.override / self.header
        header.write_text(header.read_text().replace("TICKLESS_IDLE 1", "TICKLESS_IDLE 0"))
        with self.assertRaisesRegex(RuntimeError, "TICKLESS_IDLE"):
            self.prepare()

    def test_reject_partial_sdk(self):
        (self.override / "lib/libesp_pm.a").unlink()
        with self.assertRaisesRegex(RuntimeError, "libesp_pm"):
            self.prepare()


if __name__ == "__main__":
    unittest.main()
