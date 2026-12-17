"""Generate a real GSI2 fixture with the desktop compiler for firmware interoperability."""
import importlib.util
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("gsi2", ROOT / "scripts/build_map_search_index.py")
gsi2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gsi2)


def main(target):
    rows = [
        dict(name="Trail parking", lat=35.0, lon=-80, category="parking"),
        dict(name="Trail", lat=35.1, lon=-80, kind="trail"),
        dict(name="Office", lat=35.2, lon=-80, address="125 Trail Street", category="business", kind="address"),
        dict(name="Trailhead", lat=35.3, lon=-80, category="Trail parking"),
    ]
    rows += [dict(name=f"Other location {i}", lat=35.4, lon=-80) for i in range(1000)]
    with tempfile.TemporaryDirectory() as temp:
        output = Path(temp) / "test.gsi2"
        assert gsi2.build_rows(rows + [rows[0]], output) == len(rows)
        data = output.read_bytes()
        assert struct.unpack_from("<I", data, 8)[0] == len(data)
        size, records, terms, postings, dictionary, post, directory, blob = struct.unpack_from("<8I", data, 8)
        assert records == len(rows) and dictionary == 64 and post == dictionary + terms * 44
        assert directory == post + postings * 8 and blob == directory + records * 12
        assert struct.unpack_from("<I", data, 60)[0] == gsi2.checksum(data[:60])
        keys = []
        for idx in range(terms):
            at = dictionary + idx * 44
            key, first, count, crc = struct.unpack_from("<32sIII", data, at)
            keys.append(key.rstrip(b"\0"))
            assert crc == gsi2.checksum(data[at:at+40] + struct.pack("<I", idx))
            if keys[-1] == b"trail":
                assert [struct.unpack_from("<I", data, post + j*8)[0] for j in range(first, first+count)] == [0, 1, 2, 3]
        assert keys == sorted(set(keys))
        csv_path = Path(temp) / "test.csv"
        csv_path.write_text("name,lat,lon\nTown,35,-80\n", encoding="utf-8")
        assert gsi2.build(csv_path, Path(temp) / "csv.gsi2") == 1
        try:
            gsi2.build_rows(rows, output)
            raise AssertionError("overwrite accepted")
        except ValueError:
            pass
        invalid = Path(temp) / "bad.gsi2"
        try:
            gsi2.build_rows([dict(name="Invalid", lat=91, lon=0)], invalid)
            raise AssertionError("invalid input accepted")
        except ValueError:
            assert not invalid.exists()
    # Expands only for host tests; generated files are not committed.
    with Path(target).open("w", encoding="ascii") as out:
        out.write("#pragma once\n#include <cstdint>\nstatic constexpr uint8_t gsi2_fixture[]={\n")
        for i in range(0, len(data), 32):
            out.write(",".join(str(b) for b in data[i:i+32]) + ",\n")
        out.write("};\n")


if __name__ == "__main__":
    main(sys.argv[1])
