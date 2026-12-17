#!/usr/bin/env python3
"""Synthetic PMTiles/MVT -> GSI2 interoperability and corruption regression."""
import gzip
import math
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
from build_map_search_index import build_pmtiles
from pmtiles_search import tile_xyz, decode_bytes
from split_pmtiles import split


def var(n):
    data = bytearray()
    while n >= 128:
        data.append((n & 127) | 128)
        n >>= 7
    data.append(n)
    return bytes(data)


def zig(n):
    return 2*n if n >= 0 else -2*n-1


def field(n, data):
    if isinstance(data, int):
        return var(n << 3) + var(data)
    return var((n << 3) | 2) + var(len(data)) + data


def packed(values):
    return b"".join(map(var, values))


def geometry(points, kind=1):
    if kind == 1:
        assert len(points) == 1
    x, y = points[0]
    commands = [9, zig(x), zig(y)]
    if kind != 1:
        commands.append(((len(points)-1) << 3) | 2)
        for a, b in points[1:]:
            commands.extend((zig(a-x), zig(b-y)))
            x, y = a, b
    if kind == 3:
        commands.append(15)
    return commands


def layer(name, records):
    keys, values, features = [], [], []
    for tags, typ, commands in records:
        ids = []
        for k, v in tags.items():
            if k not in keys:
                keys.append(k)
            if v not in values:
                values.append(v)
            ids.extend((keys.index(k), values.index(v)))
        features.append(field(2, packed(ids)) + field(3, typ) + field(4, packed(commands)))
    data = field(1, name.encode())
    data += b"".join(field(2, f) for f in features)
    data += b"".join(field(3, k.encode()) for k in keys)
    data += b"".join(field(4, field(1, v.encode()) if isinstance(v, str) else field(5, v)) for v in values)
    return field(3, data + field(5, 4096) + field(15, 2))


def directory(entries):
    prev = 0
    deltas = []
    for i, run, off, length in entries:
        deltas.append(i-prev)
        prev = i
    return packed([len(entries), *deltas, *(entry[1] for entry in entries), *(entry[3] for entry in entries), *(entry[2]+1 for entry in entries)])


def archive(path, compressed=True, corrupt=False, raster=False):
    compress = lambda data: gzip.compress(data, mtime=0) if compressed else data
    world = layer("place", [({"name": "Example City", "class": "city"}, 1, geometry([(1024, 1024)]))])
    detailed = layer("place", [({"name": "Example City", "class": "city"}, 1, geometry([(2048, 2048)]))])
    detailed += layer("transportation", [({"name": "Main Street", "class": "residential"}, 2, geometry([(-100, 2048), (3000, 2048)], 2))])
    detailed += layer("housenumber", [({"housenumber": 125, "addr:street": "Main Street", "addr:city": "Example City", "addr:postcode": "12345"}, 1, geometry([(2050, 2050)]))])
    detailed += layer("poi", [({"name:en": "Example Pharmacy", "name": "Other label", "amenity": "pharmacy"}, 1, geometry([(2100, 2100)])), ({"name": "Buffer copy"}, 1, geometry([(-100, 2000)])), ({"amenity": "bench"}, 1, geometry([(1000, 1000)]))])
    detailed += layer("building", [({"addr:housenumber": "7", "addr:street": "Side Street"}, 3, geometry([(2000, 2000), (2020, 2000), (2020, 2020), (2000, 2020)], 3))])
    detailed += layer("paths", [({"name": "Test Trail", "class": "path"}, 2, geometry([(500, 2000), (500, 2200)], 2))])
    if corrupt:
        detailed += layer("poi", [({"name": "Invalid"}, 1, [9, 0])])
    world, detailed = compress(world), compress(detailed)
    leaf = compress(directory([(1, 2, len(world), len(detailed))]))
    root = compress(directory([(0, 1, 0, len(world)), (1, 0, 0, len(leaf))]))
    header = bytearray(127)
    header[:8] = b"PMTiles\x03"
    off = 127
    for pos, data in [(8, root), (24, b""), (40, leaf), (56, world+detailed)]:
        struct.pack_into("<QQ", header, pos, off, len(data))
        off += len(data)
    header[97:102] = bytes((2 if compressed else 1, 2 if compressed else 1, 2 if raster else 1, 0, 1))
    path.write_bytes(header + root + leaf + world + detailed)


def read_gsi2(path):
    data = path.read_bytes()
    assert data[:4] == b"GSI2"
    count = struct.unpack_from("<I", data, 12)[0]
    directory, blob = struct.unpack_from("<II", data, 32)
    rows = []
    for i in range(count):
        offset, length = struct.unpack_from("<II", data, directory+i*12)
        record = data[blob+offset:blob+offset+length]
        lat, lon, kind, name, addr, cat = struct.unpack_from("<iiBBBB", record)
        rows.append((lat/1e7, lon/1e7, kind, record[12:12+name].decode(), record[12+name:12+name+addr].decode(), record[12+name+addr:].decode()))
    return rows


def expect_invalid(source, output):
    try:
        build_pmtiles(source, output)
        raise AssertionError("malformed archive accepted")
    except ValueError:
        assert not output.exists()


def main():
    assert [tile_xyz(i) for i in range(5)] == [(0,0,0), (1,0,0), (1,0,1), (1,1,1), (1,1,0)]
    assert tile_xyz(19078479) == (12,3423,1763)
    try:
        decode_bytes(gzip.compress(b"x"*2048), 2, 1024)
        raise AssertionError("oversized inflate accepted")
    except ValueError:
        pass
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        src, out = root/"map.pmtiles", root/"map.gsi2"
        archive(src)
        before = src.read_bytes()
        stats = {}
        # A run covers two distinct coordinates; the lower-zoom city is deduped.
        assert build_pmtiles(src, out, stats=stats) == 12
        assert stats == {"tiles": 3, "features": 12, "duplicates": 1}
        assert src.read_bytes() == before
        records = read_gsi2(out)
        assert sum(row[3] == "Example City" for row in records) == 2
        city = next(row for row in records if row[3] == "Example City" and row[0] > 0)
        assert abs(city[0] - math.degrees(math.atan(math.sinh(math.pi/2)))) < 1e-6 and city[1] == -90
        assert any(row[2] == 2 and row[3] == "125 Main Street" and "12345" in row[4] for row in records)
        assert any(row[2] == 2 and row[3] == "7 Side Street" for row in records)
        assert any(row[2] == 1 and row[3] == "Main Street" for row in records)
        assert any(row[2] == 4 and row[3] == "Test Trail" for row in records)
        assert sum(row[3] == "Example Pharmacy" and row[5] == "pharmacy" for row in records) == 2
        assert all(row[3] != "Buffer copy" and row[3] != "Other label" for row in records)
        lower = root/"low.gsi2"
        assert build_pmtiles(src, lower, 0, 0) == 1
        missing = root/"outside.gsi2"
        try:
            build_pmtiles(src, missing, 2, 3)
            raise AssertionError("out-of-coverage zoom accepted")
        except ValueError:
            assert not missing.exists()
        split_dir = root/"split"
        split(src, split_dir, 140)
        split_output = root/"split.gsi2"
        assert build_pmtiles(split_dir/"region.pmtiles.parts", split_output) == 12
        assert split_output.read_bytes() == out.read_bytes()
        raw = root/"raw.pmtiles"
        archive(raw, compressed=False)
        raw_output = root/"raw.gsi2"
        assert build_pmtiles(raw, raw_output) == 12
        assert raw_output.read_bytes() == out.read_bytes()
        malformed = root/"invalid.pmtiles"
        archive(malformed, corrupt=True)
        expect_invalid(malformed, root/"bad.gsi2")
        raster = root/"raster.pmtiles"
        archive(raster, raster=True)
        expect_invalid(raster, root/"raster.gsi2")
        # Truncated and corrupted gzip tiles do not publish an incomplete index.
        broken = root/"broken.pmtiles"
        broken.write_bytes(before[:-1])
        expect_invalid(broken, root/"truncated.gsi2")
        broken.write_bytes(before[:-1] + bytes([before[-1] ^ 1]))
        expect_invalid(broken, root/"crc.gsi2")
        try:
            build_pmtiles(src, out)
            raise AssertionError("overwrote existing output")
        except ValueError:
            assert read_gsi2(out) == records
    print("PMTiles -> GSI2 regression passed")


if __name__ == "__main__":
    main()
