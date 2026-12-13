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
            name = "sd_diskio.cpp"
            signature = "bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)"
            ret = "    return ff_sd_write(pdrv, buffer, sector, 1) == ESP_OK;"
            sources[name] = sources[name].replace(ret + "\n", "").replace(signature + "\n", signature + "\n{\n" + ret + "\n}\n")
            for name, content in sources.items():
                (root / name).write_text(content)
            patch.patch_sd_bulk_api(root)
            first = {name: (root / name).read_text() for name in sources}
            patch.patch_sd_bulk_api(root)
            self.assertEqual(first, {name: (root / name).read_text() for name in sources})
            self.assertIn("count > 4", first["sd_diskio.cpp"])
            self.assertIn("card->base_path || !card->supports_crc", first["sd_diskio.cpp"])
            self.assertIn("card->status |= STA_NOINIT", first["sd_diskio.cpp"])


    def test_raw_write_upgrade_and_repeat(self):
        # Construct the pinned-source anchors from the literal patch calls.
        # Exercise both a pristine package and a package patched by older builds.
        import ast
        tree = ast.parse(Path(patch.__file__).read_text())
        def calls(fn):
            node = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == fn)
            return [tuple(ast.literal_eval(a) for a in n.value.args)
                    for n in node.body if isinstance(n, ast.Expr)
                    and isinstance(n.value, ast.Call)
                    and isinstance(n.value.func, ast.Name) and n.value.func.id == "replace"]
        raw = calls("patch_sd_raw_api")
        bulk = calls("patch_sd_bulk_api")
        write = calls("patch_sd_write_protocol")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sources = {}
            for name, old, new in raw + bulk + write:
                # Skip anchors introduced by an earlier patch.
                if old.startswith("bool sd_write_raw") and "\n" in old:
                    continue
                if any(n == name and old in replacement for n, _, replacement in raw + bulk
                       if replacement != new):
                    continue
                if old not in sources.get(name, ""):
                    sources[name] = sources.get(name, "") + old + "\n"
            # The signature and return statement are separate literal anchors,
            # but the pristine vendor source contains a complete function.
            # Reconstruct it before applying the patches so the later write
            # protocol patch can match the signature, brace and fault reset.
            signature = "bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)"
            ret = "    return ff_sd_write(pdrv, buffer, sector, 1) == ESP_OK;"
            disk = sources["sd_diskio.cpp"]
            self.assertEqual(disk.count(signature), 1)
            self.assertEqual(disk.count(ret), 1)
            disk = disk.replace(ret + "\n", "", 1)
            disk = disk.replace(signature + "\n", signature + "\n{\n" + ret + "\n}\n", 1)
            sources["sd_diskio.cpp"] = disk
            for name, content in sources.items():
                (root / name).write_text(content)
            patch.patch_sd_raw_api(root)
            patch.patch_sd_bulk_api(root)
            patch.patch_sd_write_protocol(root)
            first = {name: (root / name).read_text() for name in sources}
            for _ in range(3):
                patch.patch_sd_raw_api(root)
                patch.patch_sd_bulk_api(root)
                patch.patch_sd_write_protocol(root)
                self.assertEqual(first, {name: (root / name).read_text() for name in sources})
            disk = first["sd_diskio.cpp"]
            self.assertEqual(disk.count("if (uint8_t(token) == 0xFE)"), 1)
            self.assertIn("if (local && res != RES_OK)", disk)
            self.assertIn("twatch_local_sd_failure(count > 1, failure)", disk)
            self.assertIn("uint32_t(millis() - started) < 100)", disk)
            self.assertIn("uint32_t(millis() - programming) < 1000)", disk)
            self.assertEqual(disk.count(patch._LOCAL_WRITE_DISPATCH), 1)
            self.assertIn("for (UINT i = 0; i < count; ++i)", disk)
            self.assertIn("buffer + i * 512U, (unsigned long long)sector + i", disk)
            self.assertIn("res = RES_ERROR;\n                    break;", disk)
            prior = disk.replace(patch._LOCAL_WRITE_DISPATCH, """        if (count > 1) {
            res = sdWriteSectors(pdrv, (const char*)buffer, sector, count) ? RES_OK : RES_ERROR;
        } else {""")
            (root / "sd_diskio.cpp").write_text(prior)
            patch.patch_sd_write_protocol(root)
            self.assertEqual(disk, (root / "sd_diskio.cpp").read_text())
            # Cached builds contain the old raw-only guard. Upgrade without
            # duplicating the wait loops or changing the raw completion checks.
            cached = disk.replace("if (uint8_t(token) == 0xFE)",
                                  "if (!card->base_path && token == 0xFE)")
            (root / "sd_diskio.cpp").write_text(cached)
            patch.patch_sd_write_protocol(root)
            self.assertEqual(disk, (root / "sd_diskio.cpp").read_text())
            # Reproduce the previous script's two duplicate insertions.
            for name, old, new in raw:
                if old in ("void SDFS::end()", "static ardu_sdcard_t* s_cards[FF_VOLUMES] = { NULL };"):
                    (root / name).write_text(first[name].replace(old, new, 1))
            patch.patch_sd_raw_api(root)
            patch.patch_sd_bulk_api(root)
            patch.patch_sd_write_protocol(root)
            self.assertEqual(first, {name: (root / name).read_text() for name in sources})
            self.assertEqual(first["sd_diskio.cpp"].count("static uint8_t twatch_sd_fault = 0;"), 1)
            self.assertEqual(first["SD.cpp"].count("bool SDFS::beginRAW("), 1)

if __name__ == "__main__":
    unittest.main()
