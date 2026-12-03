import importlib.util
from contextlib import closing
from pathlib import Path
import sqlite3
import struct
import tempfile
import unittest
import zlib

spec = importlib.util.spec_from_file_location("export_offline_map", Path(__file__).resolve().parents[2] / "scripts/export_offline_map.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def png(width=256):
    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF)
    return (module.PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, 256, 8, 0, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress((b"\x00" * (width + 1)) * 256)) + chunk(b"IEND", b""))


class OfflineMap(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name)
        self.source = self.path / "sample.mbtiles"
        self.out = self.path / "map"
        with closing(sqlite3.connect(self.source)) as db, db:
            db.executescript("CREATE TABLE metadata(name TEXT,value TEXT); CREATE TABLE tiles(zoom_level INTEGER,tile_column INTEGER,tile_row INTEGER,tile_data BLOB);")
            db.executemany("INSERT INTO metadata VALUES (?,?)", [("format", "png"), ("center", "-80,35,10"), ("attribution", "Local test")])
            db.executemany("INSERT INTO tiles VALUES (?,?,?,?)", [(2, 1, 0, png()), (4, 5, 6, png())])

    def tearDown(self):
        self.tmp.cleanup()

    def test_tms_to_xyz_and_metadata(self):
        self.assertEqual(module.export_map(self.source, self.out), (2, [2, 4]))
        self.assertEqual((self.out / "2/1/3.png").read_bytes(), png())
        self.assertTrue((self.out / "4/5/9.png").exists())
        self.assertEqual((self.out / "center.txt").read_text(), "35.0000000,-80.0000000\n")
        self.assertIn("Local test", (self.out / "attribution.txt").read_text())
        with self.assertRaises(ValueError):
            module.export_map(self.source, self.out)

    def test_filter_xyz_and_override(self):
        with closing(sqlite3.connect(self.source)) as db, db:
            db.execute("INSERT INTO metadata VALUES ('scheme','xyz')")
        self.assertEqual(module.export_map(self.source, self.out, 4, 4, (10, 20)), (1, [4]))
        self.assertTrue((self.out / "4/5/6.png").exists())
        self.assertEqual((self.out / "center.txt").read_text(), "10.0000000,20.0000000\n")

    def test_bad_tiles_leave_no_partial_map(self):
        with closing(sqlite3.connect(self.source)) as db, db:
            db.execute("UPDATE tiles SET tile_data=? WHERE zoom_level=4", (png(128),))
        with self.assertRaises(ValueError):
            module.export_map(self.source, self.out)
        self.assertFalse(self.out.exists())
        self.assertFalse(module.valid_png(b"not png"))
        self.assertFalse(module.valid_png(png()[:-1]))

    def test_source_handle_released_on_success_and_failure(self):
        module.export_map(self.source, self.out)
        renamed = self.path / "renamed.mbtiles"
        self.source.rename(renamed)
        renamed.rename(self.source)
        with closing(sqlite3.connect(self.source)) as db, db:
            db.execute("UPDATE metadata SET value='pbf' WHERE name='format'")
        with self.assertRaises(ValueError):
            module.export_map(self.source, self.path / "invalid")
        self.source.unlink()
        self.assertFalse(self.source.exists())

    def test_vector_rejected(self):
        with closing(sqlite3.connect(self.source)) as db, db:
            db.execute("UPDATE metadata SET value='pbf' WHERE name='format'")
        with self.assertRaises(ValueError):
            module.export_map(self.source, self.out)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
