#!/usr/bin/env python3
"""Build RGR1 from nodes CSV (id,lat,lon) and directed edges CSV
(source,target,distance_cm,flags). Flags: hike=1 walk=2 cycle=4 drive=8.
Optional flag bits: highway=16, trail=32.
Supply both directions explicitly when permitted. No OSM extraction.
"""
import argparse
import csv
import math
import struct
from pathlib import Path

def build(nodes_path, edges_path):
    nodes, ids = [], {}
    with open(nodes_path, newline="", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            key = row["id"]
            lat, lon = float(row["lat"]), float(row["lon"])
            if not key or key in ids or not math.isfinite(lat) or not math.isfinite(lon) or not -90 <= lat <= 90 or not -180 <= lon <= 180 or len(nodes) >= 50000:
                raise ValueError("invalid or excessive nodes")
            ids[key] = len(nodes)
            nodes.append((round(lat*10**7), round(lon*10**7)))
    adjacency = [[] for _ in nodes]
    count = 0
    with open(edges_path, newline="", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            source, target = ids[row["source"]], ids[row["target"]]
            distance, flags = int(row["distance_cm"]), int(row["flags"])
            if not 0 < distance <= 0xffffffff or not (0 < flags <= 63 and flags & 15) or count >= 150000:
                raise ValueError("invalid or excessive edges")
            adjacency[source].append((target, distance, flags))
            count += 1
    if not nodes or not count:
        raise ValueError("empty graph")
    payload = bytearray()
    offset = 0
    for (lat, lon), edges in zip(nodes, adjacency):
        payload.extend(struct.pack("<iiI", lat, lon, offset))
        offset += len(edges)
    for edges in adjacency:
        for edge in edges:
            payload.extend(struct.pack("<III", *edge))
    checksum = 2166136261
    for b in payload:
        checksum = ((checksum ^ b) * 16777619) & 0xffffffff
    return struct.pack("<4s7I", b"RGR1", 1, len(nodes), count, checksum, 12, 12, 0) + payload

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("nodes", type=Path)
    p.add_argument("edges", type=Path)
    p.add_argument("output", type=Path)
    a = p.parse_args()
    if a.output.suffix != ".rg1":
        p.error("output must end in .rg1")
    try:
        data = build(a.nodes, a.edges)
        with a.output.open("xb") as f:
            f.write(data)
    except (OSError, ValueError, KeyError) as e:
        p.error(str(e))

if __name__ == "__main__":
    main()
