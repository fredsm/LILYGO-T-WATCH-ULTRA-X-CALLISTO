#!/usr/bin/env python3
"""Export an authorized local PNG-raster MBTiles archive as watch XYZ tiles.

No network requests, dependencies, or modifications to the source archive.
"""
import argparse
from contextlib import closing
import math
from pathlib import Path
import sqlite3
import struct
import tempfile
import zlib

MAX_LAT = 85.0511287798066
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def valid_png(data):
    if not isinstance(data, bytes) or not data.startswith(PNG_SIGNATURE):
        return False
    offset = 8
    first = True
    saw_data = False
    while offset + 12 <= len(data):
        length, kind = struct.unpack_from(">I4s", data, offset)
        end = offset + 12 + length
        if end > len(data):
            return False
        payload = data[offset + 8:end - 4]
        crc = struct.unpack_from(">I", data, end - 4)[0]
        if zlib.crc32(kind + payload) & 0xFFFFFFFF != crc:
            return False
        if first:
            if kind != b"IHDR" or length != 13 or struct.unpack_from(">II", payload) != (256, 256):
                return False
            first = False
        if kind == b"IDAT":
            saw_data = True
        if kind == b"IEND":
            return length == 0 and saw_data and end == len(data)
        offset = end
    return False


def valid_center(lat, lon):
    return math.isfinite(lat) and math.isfinite(lon) and abs(lat) <= MAX_LAT and abs(lon) <= 180


def tile_center(z, x, y):
    n = 2 ** z
    return math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * (y + .5) / n)))), (x + .5) / n * 360 - 180


def export_map(source, output, minimum=0, maximum=18, center=None):
    """Write a new map directory, refusing overwrite or incompatible input."""
    source, output = Path(source).resolve(), Path(output).resolve()
    if not source.is_file():
        raise ValueError("MBTiles file not found")
    if output.exists():
        raise ValueError("Output already exists; choose a new map directory")
    if not 0 <= minimum <= maximum <= 18:
        raise ValueError("Zoom range must be within 0..18")
    if center is not None and not valid_center(*center):
        raise ValueError("Invalid region center")
    output.parent.mkdir(parents=True, exist_ok=True)
    with closing(sqlite3.connect(source.as_uri() + "?mode=ro", uri=True)) as db:
        metadata = dict(db.execute("SELECT name, value FROM metadata"))
        fmt = str(metadata.get("format", "")).lower()
        if fmt and fmt != "png":
            raise ValueError("Only 256x256 PNG raster MBTiles are supported (not vector/JPEG)")
        scheme = str(metadata.get("scheme", "tms")).lower()
        if scheme not in ("tms", "xyz"):
            raise ValueError("Unsupported tile coordinate scheme")
        # MBTiles uses TMS rows by default (south origin); the watch uses XYZ.
        if center is None:
            try:
                lon, lat = [float(v) for v in metadata.get("center", "").split(",")[:2]]
                if valid_center(lat, lon):
                    center = (lat, lon)
            except (ValueError, TypeError):
                pass
        with tempfile.TemporaryDirectory(prefix=".watch-map-", dir=output.parent) as tmp:
            staged = Path(tmp) / "map"
            staged.mkdir()
            count = 0
            zooms = set()
            first_center = None
            rows = db.execute(
                "SELECT zoom_level, tile_column, tile_row, tile_data FROM tiles "
                "WHERE zoom_level BETWEEN ? AND ? ORDER BY zoom_level",
                (minimum, maximum))
            for z, x, row, data in rows:
                if not all(isinstance(v, int) for v in (z, x, row)) or not 0 <= z <= 18:
                    raise ValueError("Invalid tile coordinate")
                n = 1 << z
                if not 0 <= x < n or not 0 <= row < n or not valid_png(data):
                    raise ValueError(f"Invalid or unsupported PNG tile: {z}/{x}/{row}")
                y = n - 1 - row if scheme == "tms" else row
                path = staged / str(z) / str(x) / f"{y}.png"
                path.parent.mkdir(parents=True, exist_ok=True)
                with path.open("xb") as f:
                    f.write(data)
                count += 1
                zooms.add(z)
                if first_center is None:
                    first_center = tile_center(z, x, y)
            if not count:
                raise ValueError("No tiles in selected zoom range")
            lat, lon = center or first_center
            (staged / "center.txt").write_text(f"{lat:.7f},{lon:.7f}\n", encoding="ascii")
            # Preserve source attribution/license in the map pack for the user.
            notes = [f"{key}: {metadata[key]}" for key in ("name", "description", "attribution", "license") if metadata.get(key)]
            if notes:
                (staged / "attribution.txt").write_text("\n".join(notes) + "\n", encoding="utf-8")
            if output.exists():
                raise ValueError("Output appeared during export; refusing overwrite")
            staged.rename(output)
    return count, sorted(zooms)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Local PNG raster .mbtiles file")
    parser.add_argument("output", type=Path, help="New output directory (copy as /map to SD)")
    parser.add_argument("--min-zoom", type=int, default=0)
    parser.add_argument("--max-zoom", type=int, default=18)
    parser.add_argument("--center", type=float, nargs=2, metavar=("LAT", "LON"))
    args = parser.parse_args()
    try:
        count, zooms = export_map(args.source, args.output, args.min_zoom, args.max_zoom, args.center)
    except (ValueError, OSError, sqlite3.Error) as exc:
        parser.exit(1, f"Export failed: {exc}\n")
    print(f"Exported {count} tiles; zooms {', '.join(map(str, zooms))}; copy {args.output} as /map to SD.")


if __name__ == "__main__":
    main()
