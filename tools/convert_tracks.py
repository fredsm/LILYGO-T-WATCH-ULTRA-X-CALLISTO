"""Convert CALLISTO's legacy gps_tracks.csv into opt-in GPX map layers.

Usage: python tools/convert_tracks.py gps_tracks.csv /path/to/SD/maps/mapsdata/Tracks
Original CSV is never modified. Each session (and each 8000-point chunk)
is published separately; invalid/truncated rows break segments.
"""
import argparse
import csv
import math
from pathlib import Path
import tempfile
import os

LIMIT = 8000


def convert(source: Path, destination: Path) -> int:
    destination.mkdir(parents=True, exist_ok=True)
    output = None
    session = None
    previous_elapsed = None
    count = completed = 0
    segment = False
    total = 0

    def close():
        nonlocal output, count, completed, segment
        if output is None:
            return
        try:
            if segment:
                output.write("</trkseg>\n")
            output.write("</trk></gpx>\n")
            output.flush()
            os.fsync(output.fileno())
            output.close()
            # Exclusive destination creation prevents overwriting prior conversions.
            while True:
                completed += 1
                path = destination / f"Legacy-{completed:04d}.gpx"
                try:
                    fd = path.open("xb")
                except FileExistsError:
                    continue
                try:
                    with fd, open(output.name, "rb") as data:
                        while chunk := data.read(8192):
                            fd.write(chunk)
                except BaseException:
                    path.unlink(missing_ok=True)
                    raise
                break
        finally:
            output.close()
            Path(output.name).unlink(missing_ok=True)
            output = None
            count = 0
            segment = False

    try:
        with source.open(encoding="utf-8", errors="replace", newline="") as data:
            for row in csv.reader(data):
                if row and row[0].startswith("# session"):
                    close()
                    session = previous_elapsed = None
                    continue
                try:
                    if len(row) != 4:
                        raise ValueError()
                    sid, elapsed = int(row[0]), int(row[1])
                    lat, lon = float(row[2]), float(row[3])
                    if not (0 <= sid <= 0xFFFFFFFF and 0 <= elapsed <= 0xFFFFFFFF
                            and math.isfinite(lat) and math.isfinite(lon)
                            and -90 <= lat <= 90 and -180 <= lon <= 180):
                        raise ValueError()
                except ValueError:
                    if segment:
                        output.write("</trkseg>\n")
                        segment = False
                    previous_elapsed = None
                    continue
                if session != sid or (previous_elapsed is not None and elapsed < previous_elapsed) or count == LIMIT:
                    close()
                if output is None:
                    output = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n",
                                                         suffix=".tmp", delete=False)
                    output.write('<?xml version="1.0" encoding="UTF-8"?>\n'
                                 '<gpx version="1.1" creator="CALLISTO" xmlns="http://www.topografix.com/GPX/1/1">'
                                 '<trk><name>Legacy recording</name>\n')
                if segment and previous_elapsed is not None and elapsed - previous_elapsed > 15000:
                    output.write("</trkseg>\n")
                    segment = False
                if not segment:
                    output.write("<trkseg>\n")
                    segment = True
                output.write(f'<trkpt lat="{lat:.7f}" lon="{lon:.7f}"/>\n')
                session, previous_elapsed = sid, elapsed
                count += 1
                total += 1
        close()
        return total
    finally:
        if output:
            output.close()
            Path(output.name).unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    print(f"Converted {convert(args.csv, args.destination)} points (source preserved).")
