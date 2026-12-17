"""Fixture: real PMTiles/MVT with enough unique tokens for external merge runs."""
import gzip
import struct
import sys
import tempfile
from pathlib import Path
from test_pmtiles_search import layer, geometry, directory


def main(path):
    records = [({"name": f"Location {i} Common", "class": "town"}, 1, geometry([(1000+i, 2000)])) for i in range(600)]
    records.append(({"housenumber": 125, "addr:street": "Main Street", "addr:city": "Example City"}, 1, geometry([(2048, 2048)])))
    tile = gzip.compress(layer("place", records[:-1]) + layer("housenumber", records[-1:]), mtime=0)
    root = gzip.compress(directory([(0, 1, 0, len(tile))]), mtime=0)
    header = bytearray(127)
    header[:8] = b"PMTiles\x03"
    struct.pack_into("<QQ", header, 8, 127, len(root))
    struct.pack_into("<QQ", header, 56, 127+len(root), len(tile))
    header[97:102] = bytes((2,2,1,0,0))
    data = bytes(header) + root + tile
    with Path(path).open("w", encoding="ascii") as out:
        out.write("#pragma once\n#include <cstdint>\nstatic constexpr uint8_t pmtiles_gsi2_fixture[]={\n")
        for i in range(0, len(data), 32):
            out.write(",".join(str(b) for b in data[i:i+32]) + ",\n")
        out.write("};\n")


if __name__ == "__main__":
    main(sys.argv[1])
