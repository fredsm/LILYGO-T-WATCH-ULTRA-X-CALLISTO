#!/usr/bin/env python3
"""Prepare a Catima export for the watch's offline SD import (no dependencies)."""
import argparse
from pathlib import Path
import re
import zipfile

def prepare(archive: Path, sd: Path):
    dest = sd / "IDWallet" / "import"
    with zipfile.ZipFile(archive) as z:
        # Catima's documented v2 names. Never extract arbitrary ZIP paths.
        files = [i for i in z.infolist() if i.filename == "catima.csv"
                 or re.fullmatch(r"card_[0-9]{1,10}_(front|back|icon)\.png", i.filename)]
        csvs = [i for i in files if i.filename == "catima.csv"]
        if len(csvs) != 1 or len({i.filename for i in files}) != len(files):
            raise ValueError("Expected exactly one catima.csv and unique image names")
        if any(i.flag_bits & 1 for i in files):
            raise ValueError("Export without a password or extract locally with an AES ZIP tool")
        if csvs[0].file_size > 512 * 1024:
            raise ValueError("CSV exceeds watch import limit (512 KiB)")
        if len(files) > 1000 or sum(i.file_size for i in files) > 128 * 1024 * 1024:
            raise ValueError("Backup exceeds import safety limits")
        dest.mkdir(parents=True, exist_ok=True)
        # Disallow mixing old and new backups; prevents mismatched old photos.
        if any(p.name == "catima.csv" or re.fullmatch(r"card_[0-9]+_(front|back|icon)\.png", p.name) for p in dest.iterdir()):
            raise ValueError(f"Move the previous import out of {dest} first")
        skipped = 0
        for i in files:
            if i.file_size > 512 * 1024:
                skipped += 1
                continue
            with z.open(i) as f:
                data = f.read(512 * 1024 + 1)
            if len(data) > 512 * 1024:
                raise ValueError("ZIP size limit exceeded")
            (dest / i.filename).write_bytes(data)
    print(f"Prepared {dest}; {skipped} oversized images skipped.")
    print("On the watch: Tools > IDWallet > Import Catima > Import CSV.")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backup", type=Path)
    parser.add_argument("sd_root", type=Path)
    args = parser.parse_args()
    try:
        prepare(args.backup, args.sd_root)
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile) as e:
        parser.exit(1, f"Import preparation failed: {e}\n")
