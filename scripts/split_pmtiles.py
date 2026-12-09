#!/usr/bin/env python3
"""Split a PMTiles v3 archive into FAT32-safe files for T-Watch Maps."""
import argparse
from pathlib import Path
import struct

def split(source: Path, destination: Path, part_size: int = 2**30):
    if not 127 <= part_size <= 0xffff0000:
        raise ValueError("part size must be 127..4294901760 bytes")
    size = source.stat().st_size
    if size < 127:
        raise ValueError("archive too short")
    count = (size + part_size - 1) // part_size
    if count > 128:
        raise ValueError("archive would require more than 128 parts")
    destination.mkdir(parents=True, exist_ok=True)
    base = destination / "region.pmtiles"
    manifest = destination / "region.pmtiles.parts"
    # Do not overwrite an existing archive or partial transfer.
    if base.exists() or manifest.exists() or any(destination.glob("region.pmtiles.[0-9][0-9][0-9]")):
        raise FileExistsError("destination already contains a region archive")
    created = []
    try:
        with source.open("rb") as inp:
            header = inp.read(127)
            if header[:8] != b"PMTiles\x03":
                raise ValueError("expected PMTiles v3")
            for off in (8, 24, 40, 56):
                start, length = struct.unpack_from("<QQ", header, off)
                if start > size or length > size - start or (length and start < 127):
                    raise ValueError("archive section outside file")
            inp.seek(0)
            remaining = size
            for index in range(count):
                path = destination / f"region.pmtiles.{index:03d}"
                with path.open("xb") as out:
                    created.append(path)
                    left = min(part_size, remaining)
                    remaining -= left
                    while left:
                        data = inp.read(min(left, 1024*1024))
                        if not data:
                            raise IOError("source changed during split")
                        out.write(data)
                        left -= len(data)
            if inp.read(1):
                raise IOError("source changed during split")
        with manifest.open("x", encoding="ascii", newline="\n") as out:
            created.append(manifest)
            out.write(f"PMTSPLIT1\n{part_size}\n{size}\n")
    except BaseException:
        for path in reversed(created):
            path.unlink(missing_ok=True)
        raise
    return count

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("destination", type=Path, help="SD map folder")
    parser.add_argument("--part-bytes", type=int, default=2**30)
    args = parser.parse_args()
    print(f"Created {split(args.archive, args.destination, args.part_bytes)} parts")
