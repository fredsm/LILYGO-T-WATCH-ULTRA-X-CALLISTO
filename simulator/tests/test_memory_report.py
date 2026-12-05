"""Exercise actual static-RAM CI parsing and independent region limits."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("memory_report", ROOT / "scripts/memory_report.py")
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)

class MemoryReportTest(unittest.TestCase):
    def run_report(self, dram, iram, fail):
        sections = f"""
  0 .dram0.data {dram:08x} 3fc90000 3fc90000 0 2**2
  1 .dram0.dummy 00012c38 3fc80000 3fc80000 0 2**2
  2 .iram0.text {iram:08x} 40370000 40370000 0 2**2
  3 .rtc.dummy 00000021 600fe000 600fe000 0 2**2
  4 .ext_ram.bss 00001000 3d000000 3d000000 0 2**2
"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = root / "memory-report.md"
            mapfile = root / "firmware.map"
            mapfile.touch()
            args = ["memory_report.py", str(root / "firmware.elf"), "--objdump", "fake",
                    "--map", str(mapfile), "--out", str(path), "--profile", "twatch_ultra"]
            with patch("sys.argv", args), patch.object(report.subprocess, "check_output", side_effect=[sections, ""]), contextlib.redirect_stdout(io.StringIO()):
                if fail:
                    with self.assertRaises(SystemExit):
                        report.main()
                else:
                    report.main()
            data = json.loads(path.with_suffix(".json").read_text())
            self.assertEqual(data["totals"]["internal"], dram + iram)
            self.assertEqual(data["totals"]["external"], 4096)
            self.assertEqual(data["regression"], fail)
            self.assertEqual(data["dram_bytes"], dram)
            self.assertEqual(data["iram_bytes"], iram)
    def test_baseline_passes_and_alias_not_counted(self):
        self.run_report(155072, 93239, False)
    def test_dram_growth_fails_even_with_iram_saving(self):
        self.run_report(155072 + 2049, 1, True)
    def test_iram_growth_fails_even_with_dram_saving(self):
        self.run_report(1, 93239 + 2049, True)

if __name__ == "__main__":
    unittest.main()
