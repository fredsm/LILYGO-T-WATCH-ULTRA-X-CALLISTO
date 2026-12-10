#!/usr/bin/env python3
"""Convert a geographic CSV to a portable Callisto GSI1 sidecar.
Required columns: name,lat,lon. Optional: address,category,kind.
Input coordinates must be WGS84. No geocoding or network calls.
"""
import argparse
import csv
import math
import os
import struct
from pathlib import Path

KINDS = {"place": 0, "street": 1, "address": 2, "poi": 3, "trail": 4}
LIMIT = 1_000_000

def field(value, size, required=False):
    data = (value or "").encode("utf-8")
    if (required and not data) or len(data) >= size or any(c < 32 or c == 127 for c in data):
        raise ValueError(f"invalid text field (limit {size-1} UTF-8 bytes)")
    return data.ljust(size, b"\0")

def record(row):
    lat, lon = float(row["lat"]), float(row["lon"])
    if not math.isfinite(lat) or not math.isfinite(lon) or not -90 <= lat <= 90 or not -180 <= lon <= 180:
        raise ValueError("invalid coordinates")
    kind = KINDS[(row.get("kind") or "place").lower()]
    return (struct.pack("<iiB3x", round(lat*1e7), round(lon*1e7), kind)
            + field(row["name"], 64, True) + field(row.get("address"), 128)
            + field(row.get("category"), 32) + bytes(20))

def build(source, target):
    target = Path(target)
    if target.suffix != ".gsi" or target.exists():
        raise ValueError("output must be a new .gsi file")
    temp = target.with_name(target.name + ".tmp")
    count, checksum = 0, 2166136261
    try:
        with open(source, encoding="utf-8-sig", newline="") as src, temp.open("xb") as out:
            reader = csv.DictReader(src)
            if not {"name", "lat", "lon"} <= set(reader.fieldnames or []):
                raise ValueError("CSV requires name,lat,lon")
            out.write(bytes(32))
            for row in reader:
                if count == LIMIT:
                    raise ValueError("record limit exceeded; split regional data")
                data = record(row)
                assert len(data) == 256
                for b in data:
                    checksum = ((checksum ^ b) * 16777619) & 0xffffffff
                out.write(data)
                count += 1
            out.seek(0)
            out.write(struct.pack("<4sIIII12x", b"GSI1", 1, 256, count, checksum))
            out.flush()
            os.fsync(out.fileno())
        if target.exists():
            raise ValueError("output already exists")
        temp.rename(target)
    except BaseException:
        # Never remove another process's pre-existing temporary file.
        # The exclusive open above owns temp only after successful creation.
        raise
    return count

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("csv")
    p.add_argument("output")
    args = p.parse_args()
    print(f"Wrote {build(args.csv, args.output)} searchable locations")
