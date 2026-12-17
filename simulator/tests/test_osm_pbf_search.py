#!/usr/bin/env python3
"""Synthetic raw/zlib OSM PBF to GSI2 regression, also generates C++ fixture."""
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

from test_pmtiles_search import zig, field, packed, read_gsi2
from build_map_search_index import build_osm, checksum


def blob(kind, data, compressed=True):
    payload = field(2, len(data)) + field(3, zlib.compress(data)) if compressed else field(1, data)
    header = field(1, kind) + field(3, len(payload))
    return struct.pack(">I", len(header)) + header + payload


def delta(values):
    prev = 0
    for value in values:
        yield zig(value-prev)
        prev = value


def snapshot(compressed=True, malformed=False, history=False, bad_index=False):
    required = field(4, b"OsmSchema-V0.6") + field(4, b"DenseNodes")
    if history:
        required += field(4, b"HistoricalInformation")
    strings = [""]
    def sid(s):
        if s not in strings:
            strings.append(s)
        return strings.index(s)
    def tags(t):
        return field(2, packed(sid(k) for k in t)) + field(3, packed(sid(v) for v in t.values()))
    def node(i, y, x, t):
        return field(1, zig(i))+tags(t)+field(8, zig(y))+field(9, zig(x))
    def way(i, refs, t):
        return field(1, i)+tags(t)+field(8, packed(delta(refs)))
    def relation(i, members, t):
        return (field(1, i)+tags(t)+field(8, packed(sid(r) for _, _, r in members))
                +field(9, packed(delta(i for i, _, _ in members)))+field(10, packed(typ for _, typ, _ in members)))
    # Nondefault granularity and signed offsets; resulting lat 35, lon -80.
    y, x = 175000000, -400000000
    normal = node(1, y, x, {"place": "city", "name": "Example City"})
    d_ids = [2, 3, 4, 5, 6, 7, 8]
    d_y = [y, y+1000, y+1000, y, y+2000, y+3000, y+4000]
    d_x = [x, x, x+1000, x+1000, x+2000, x+3000, x+4000]
    tagged = [
        {"addr:housenumber": "125", "addr:street": "Main Street", "addr:city": "Example City", "addr:postcode": "28115"},
        {}, {}, {}, {"amenity": "pharmacy", "name": "Other label", "name:en": "Example Pharmacy"},
        {"amenity": "drinking_water"}, {"addr:housenumber": "9", "addr:place": "Example Hamlet"}
    ]
    kv = []
    for t in tagged:
        for k, v in t.items():
            kv.extend((sid(k), sid(v)))
        kv.append(0)
    if malformed:
        kv.pop()
    if bad_index:
        kv[0] = 9999999
    dense = field(1, packed(delta(d_ids)))+field(8, packed(delta(d_y)))+field(9, packed(delta(d_x)))+field(10, packed(kv))
    # Test relation and ways before nodes: resolution must not depend on order.
    ways = b"".join(field(3, way(i, refs, t)) for i, refs, t in [
        (11, [2, 3, 4], {"highway": "residential", "name": "Main Street"}),
        (12, [2,3,4,5,2], {"building": "yes", "addr:housenumber":"7", "addr:street":"Side Street"}),
        (13, [3,4], {"highway": "footway", "name":"Creek Trail"}),
        (14, [4, 999], {"highway":"residential", "name":"Missing Road"}),
        (15, [2,3,4,5,2], {}),
        (16, [2,3], {"highway":"residential", "name":"Main Street"}),
    ])
    relations = b"".join(field(4, relation(i, m, t)) for i, m, t in [
        (21, [(15,1,"outer")], {"type":"multipolygon","leisure":"park","name":"Example Park"}),
        (22, [(13,1,"")], {"type":"route","route":"hiking","name":"Long Hike"}),
        (23, [(1,0,"admin_centre"),(999,1,"outer")], {"type":"boundary","boundary":"administrative","name":"Example County"}),
        (24, [(999,1,"outer")], {"type":"multipolygon","leisure":"park","name":"Missing Park"}),
    ])
    def block(groups):
        table = b"".join(field(1, s.encode("utf-8")) for s in strings)
        return (field(1, table)+b"".join(field(2, g) for g in groups)+field(17, 200)
                +field(19, 1000)+field(20, (1<<64)-1000))
    return (blob(b"OSMHeader", required, compressed)
            +blob(b"OSMData", block([relations, ways]), compressed)
            +blob(b"OSMData", block([field(1, normal), field(2, dense)]), compressed))


def invalid(source, output, data):
    source.write_bytes(data)
    try:
        build_osm(source, output)
        raise AssertionError("invalid PBF accepted")
    except (ValueError, OSError):
        assert not output.exists()


def main(target=None):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        source, out = root/"region.osm.pbf", root/"region.gsi2"
        data = snapshot()
        source.write_bytes(data)
        stats = {}
        assert build_osm(source, out, stats=stats) == 11, stats
        assert stats == dict(nodes=8, ways=6, relations=4, incomplete=2, duplicates=1, filtered=0), stats
        assert source.read_bytes() == data
        rows = read_gsi2(out)
        named = {r[3]: r for r in rows}
        assert named["Example City"][:3] == (35.000001, -80.000001, 0)
        assert named["125 Main Street"][2:5] == (2,"125 Main Street","125 Main Street, Example City, 28115")
        assert named["7 Side Street"][:3] == (35.000101,-79.999901,2)
        assert named["9 Example Hamlet"][2] == 2
        assert named["Example Pharmacy"][2] == 3 and named["Example Pharmacy"][5] == "pharmacy"
        assert named["Drinking Water"][2] == 3
        assert named["Main Street"][2] == 1 and named["Creek Trail"][2] == 4
        assert named["Example Park"][:3] == (35.000101,-79.999901,3)
        assert named["Long Hike"][2] == 4
        assert named["Example County"][:2] == named["Example City"][:2]
        assert not {"Missing Road","Missing Park","Other label"} & named.keys()
        original = out.read_bytes()
        source.write_bytes(snapshot(False))
        raw = root/"raw.gsi2"
        assert build_osm(source, raw) == 11 and original == raw.read_bytes()
        bounded = root/"bounded.gsi2"
        assert build_osm(source, bounded, bbox=(-80.01,34.99,-79.99999,35.00005)) == 3
        assert {r[3] for r in read_gsi2(bounded)} == {"125 Main Street","Example City","Example County"}
        try:
            build_osm(source, out)
            raise AssertionError("overwrite accepted")
        except ValueError:
            assert out.read_bytes() == original
        # Test the public CLI, not just the imported helper.
        script = Path(__file__).resolve().parents[2]/"scripts"/"build_map_search_index.py"
        cli_out = root/"cli.gsi2"
        command = [sys.executable, "-B", str(script), str(source), str(cli_out)]
        cli = subprocess.run(command, capture_output=True, text=True)
        assert cli.returncode == 0 and "Wrote 11 searchable locations" in cli.stdout, cli.stderr
        assert cli_out.read_bytes() == original
        for options in (["--min-zoom", "9"], ["--bbox", "181", "0", "182", "1"]):
            failed = subprocess.run([*command[:4], str(root/"rejected.gsi2"), *options], capture_output=True, text=True)
            assert failed.returncode != 0 and not (root/"rejected.gsi2").exists()
        bad = root/"bad.gsi2"
        for contents in (data[:-1], data[:-1]+bytes([data[-1]^1]), snapshot(malformed=True),
                         snapshot(history=True), snapshot(bad_index=True), b""):
            invalid(source, bad, contents)
        assert not list(root.glob("gsi2-*"))
        # Verify format checksum and emit a real desktop-produced C++ fixture.
        assert struct.unpack_from("<I", original, 60)[0] == checksum(original[:60])
        if target:
            with Path(target).open("w", encoding="ascii") as f:
                f.write("#pragma once\n#include <cstdint>\nstatic constexpr uint8_t osm_gsi2_fixture[]={\n")
                for pos in range(0, len(original), 32):
                    f.write(",".join(str(b) for b in original[pos:pos+32])+",\n")
                f.write("};\n")
    print("OSM PBF -> GSI2 regression passed")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else None)
