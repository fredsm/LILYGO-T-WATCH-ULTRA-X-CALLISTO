#!/usr/bin/env python3
"""Compile WGS84 CSV, vector PMTiles or OSM PBF into CALLISTO GSI2 (see docs/gsi2.md)."""
import argparse
import csv
import math
import os
import shutil
import sqlite3
import struct
import tempfile
from pathlib import Path
from contextlib import closing

KINDS = {"place": 0, "street": 1, "address": 2, "poi": 3, "trail": 4}
LIMIT = 1_000_000
TOKEN_LIMIT = 2_000_000
POSTING_LIMIT = 16_000_000
SEED = 2166136261


def checksum(data, value=SEED):
    for b in data:
        value = ((value ^ b) * 16777619) & 0xffffffff
    return value


def field(value, size, required=False):
    data = (value or "").encode("utf-8")
    if (required and not data) or len(data) >= size or any(c < 32 or c == 127 for c in data):
        raise ValueError(f"invalid text field (limit {size-1} UTF-8 bytes)")
    return data


def tokens(data):
    """Match the firmware's ASCII folding and byte-oriented word boundaries."""
    token = bytearray()
    for c in data + b" ":
        if 65 <= c <= 90:
            c += 32
        if c >= 128 or 97 <= c <= 122 or 48 <= c <= 57:
            if len(token) < 31:
                token.append(c)
        elif token:
            yield bytes(token)
            token.clear()


def record(row):
    lat, lon = float(row["lat"]), float(row["lon"])
    if not math.isfinite(lat) or not math.isfinite(lon) or not -90 <= lat <= 90 or not -180 <= lon <= 180:
        raise ValueError("invalid coordinates")
    kind = KINDS[(row.get("kind") or "place").lower()]
    name, address, category = (field(row["name"], 64, True), field(row.get("address"), 128), field(row.get("category"), 32))
    data = struct.pack("<iiBBBB", round(lat*1e7), round(lon*1e7), kind, len(name), len(address), len(category)) + name + address + category
    return data, set(tokens(b" ".join((name, address, category))))


def build_rows(rows, target):
    """Shared desktop output entry point for CSV, PMTiles and OSM extractors.

    SQLite is a temporary disk-backed sort/dedup engine, not part of GSI2 or
    watch firmware. Output files are assembled only after all input is valid.
    """
    target = Path(target)
    if target.suffix != ".gsi2" or target.exists():
        raise ValueError("output must be a new .gsi2 file")
    with tempfile.TemporaryDirectory(prefix="gsi2-", dir=target.parent) as tmp:
        temp = Path(tmp)
        db = sqlite3.connect(temp / "sort.db")
        count = 0
        try:
            db.execute("PRAGMA temp_store=FILE")
            db.execute("PRAGMA cache_size=-8192")
            db.execute("CREATE TABLE records(data BLOB PRIMARY KEY) WITHOUT ROWID")
            db.execute("CREATE TABLE postings(token BLOB, id INTEGER, PRIMARY KEY(token,id)) WITHOUT ROWID")
            with (temp / "records").open("wb") as records, (temp / "directory").open("wb") as directory:
                for row in rows:
                    data, keys = record(row)
                    if not keys:
                        raise ValueError("record has no searchable words")
                    if not db.execute("INSERT OR IGNORE INTO records VALUES (?)", (data,)).rowcount:
                        continue
                    if count >= LIMIT:
                        raise ValueError("record limit exceeded; split regional data")
                    entry = struct.pack("<II", records.tell(), len(data))
                    directory.write(entry + struct.pack("<I", checksum(entry + struct.pack("<I", count) + data)))
                    records.write(data)
                    db.executemany("INSERT INTO postings VALUES (?,?)", ((key, count) for key in keys))
                    count += 1
                    if count % 10000 == 0:
                        db.commit()
            db.commit()
            term_count = posting_count = 0
            with (temp / "dictionary").open("wb") as dictionary, (temp / "postings").open("wb") as postings:
                key, first = None, 0
                def finish_term():
                    nonlocal term_count
                    if term_count >= TOKEN_LIMIT:
                        raise ValueError("token limit exceeded; split regional data")
                    entry = struct.pack("<32sII", key, first, posting_count-first)
                    dictionary.write(entry + struct.pack("<I", checksum(entry + struct.pack("<I", term_count))))
                    term_count += 1
                for word, ident in db.execute("SELECT token,id FROM postings ORDER BY token,id"):
                    if word != key:
                        if key is not None:
                            finish_term()
                        key, first = word, posting_count
                    if posting_count >= POSTING_LIMIT:
                        raise ValueError("posting limit exceeded; split regional data")
                    entry = struct.pack("<I", ident)
                    postings.write(entry + struct.pack("<I", checksum(entry + struct.pack("<II", term_count, posting_count))))
                    posting_count += 1
                if key is not None:
                    finish_term()
        finally:
            db.close()
        paths = [temp / name for name in ("dictionary", "postings", "directory", "records")]
        offsets, size = [], 64
        for path in paths:
            offsets.append(size)
            size += path.stat().st_size
        if size > 0xffffffff:
            raise ValueError("GSI2 exceeds FAT32 file limit")
        header = struct.pack("<4s9I20x", b"GSI2", 2, size, count, term_count, posting_count, *offsets)
        out_path = temp / "complete.gsi2"
        with out_path.open("wb") as out:
            out.write(header + struct.pack("<I", checksum(header)))
            for path in paths:
                with path.open("rb") as src:
                    shutil.copyfileobj(src, out, 1024*1024)
            out.flush()
            os.fsync(out.fileno())
        if target.exists():
            raise ValueError("output already exists")
        # Windows rename is no-replace; POSIX link publishes atomically without overwriting.
        if os.name == "nt":
            out_path.rename(target)
        else:
            os.link(out_path, target)
    return count


def build(source, target):
    with open(source, encoding="utf-8-sig", newline="") as src:
        reader = csv.DictReader(src)
        if not {"name", "lat", "lon"} <= set(reader.fieldnames or []):
            raise ValueError("CSV requires name,lat,lon")
        return build_rows(reader, target)


def build_pmtiles(source, target, min_zoom=None, max_zoom=None, stats=None):
    if __package__:
        from .pmtiles_search import extract_rows
    else:
        from pmtiles_search import extract_rows
    with closing(extract_rows(source, min_zoom, max_zoom, stats, Path(target).parent)) as rows:
        count = build_rows(rows, target)
    return count


def build_osm(source, target, bbox=None, stats=None):
    if __package__:
        from .osm_pbf_search import extract_rows
    else:
        from osm_pbf_search import extract_rows
    with closing(extract_rows(source, bbox, stats, Path(target).parent)) as rows:
        return build_rows(rows, target)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", help="CSV, vector .pmtiles/.pmtiles.parts or OSM .pbf")
    p.add_argument("output")
    p.add_argument("--min-zoom", type=int, help="minimum PMTiles zoom (default archive minimum)")
    p.add_argument("--max-zoom", type=int, help="maximum PMTiles zoom (default archive maximum)")
    p.add_argument("--bbox", type=float, nargs=4, metavar=("WEST", "SOUTH", "EAST", "NORTH"), help="OSM PBF output bounds (WGS84)")
    args = p.parse_args()
    try:
        is_osm = args.source.lower().endswith(".pbf")
        if args.bbox is not None and not is_osm:
            raise ValueError("bbox filter requires OSM PBF input")
        if is_osm:
            if args.min_zoom is not None or args.max_zoom is not None:
                raise ValueError("zoom filters require PMTiles input")
            stats = {}
            count = build_osm(args.source, args.output, args.bbox, stats)
            print(f"Scanned {stats['nodes']} nodes, {stats['ways']} ways; processed {stats['relations']} searchable relations")
            print(f"Skipped {stats['incomplete']} incomplete geometries, {stats['duplicates']} repeated street/trail labels, {stats['filtered']} outside bounds")
        elif args.source.lower().endswith((".pmtiles", ".pmtiles.parts")):
            stats = {}
            count = build_pmtiles(args.source, args.output, args.min_zoom, args.max_zoom, stats)
            print(f"Scanned {stats['tiles']} tiles; {stats['duplicates']} geographic duplicates skipped")
        elif args.source.lower().endswith(".csv"):
            if args.min_zoom is not None or args.max_zoom is not None:
                raise ValueError("zoom filters require PMTiles input")
            count = build(args.source, args.output)
        else:
            raise ValueError("unsupported input; use .csv, .pmtiles, .pmtiles.parts or .pbf")
        print(f"Wrote {count} searchable locations")
    except (ValueError, OSError, sqlite3.Error) as error:
        p.exit(1, f"GSI2 build failed: {error}\n")
