import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    "patch_spi_clients", Path(__file__).resolve().parents[2] / "scripts/patch_spi_clients.py")
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)

class PatchTest(unittest.TestCase):
    def test_repeated_and_changed_source(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            radio = root / "RadioLib/src/hal/Arduino/ArduinoHal.cpp"
            nfc = root / "ST25R3916/src/st25r3916_com.cpp"
            radio.parent.mkdir(parents=True)
            nfc.parent.mkdir(parents=True)
            radio.write_text('#include "ArduinoHal.h"\nspi->beginTransaction(spiSettings);\nspi->endTransaction();\n')
            nfc.write_text('#include "rfal_rfst25r3916.h"\n' +
                ('dev_spi->beginTransaction(SPISettings(spi_speed, MSBFIRST, SPI_MODE1));\n'
                 'dev_spi->endTransaction();\n') * 11)
            patch.patch_clients(root)
            first = (radio.read_text(), nfc.read_text())
            patch.patch_clients(root)
            self.assertEqual(first, (radio.read_text(), nfc.read_text()))
            self.assertEqual(first[1].count('twatch_spi_end_tagged(dev_spi);'), 11)
            self.assertIn('twatch_spi_begin_tagged(spi, spiSettings, 1);', first[0])
            radio.write_text(first[0] + 'spi->endTransaction();\n')
            with self.assertRaises(RuntimeError):
                patch.patch_clients(root)

    def test_raw_bulk_api_idempotent(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sources = {
                "SD.h": "    bool readRAW(uint8_t* buffer, uint32_t sector);\n",
                "sd_diskio.h": "bool sd_read_raw(uint8_t pdrv, uint8_t* buffer, uint32_t sector);\n",
                "SD.cpp": "bool SDFS::writeRAW(uint8_t* buffer, uint32_t sector)\n",
                "sd_diskio.cpp": "bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)\n",
            }
            for name, content in sources.items():
                (root / name).write_text(content)
            patch.patch_sd_bulk_api(root)
            first = {name: (root / name).read_text() for name in sources}
            patch.patch_sd_bulk_api(root)
            self.assertEqual(first, {name: (root / name).read_text() for name in sources})
            self.assertIn("count > 4", first["sd_diskio.cpp"])
            self.assertIn("card->base_path || !card->supports_crc", first["sd_diskio.cpp"])
            self.assertIn("card->status |= STA_NOINIT", first["sd_diskio.cpp"])

if __name__ == "__main__":
    unittest.main()
