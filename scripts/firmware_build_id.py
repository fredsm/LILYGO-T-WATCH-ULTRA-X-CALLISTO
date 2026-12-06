"""Stable source fingerprint, not a timestamp or a mutable branch name."""
import hashlib
from pathlib import Path

def fingerprint(root):
    root = Path(root)
    files = [root / n for n in ("platformio.ini", "partitions.csv")]
    for d in ("src", "sdk", "config", "scripts", "variants", "boards", "lib"):
        files.extend(p for p in (root / d).rglob("*") if p.is_file()
                     and not any(x.startswith(".") or x == "__pycache__" for x in p.relative_to(root).parts)
                     and p.suffix not in (".pyc", ".o", ".a")
                     and not p.relative_to(root).as_posix().startswith(("lib/esp-sr/models/", "lib/esp-sr/libs/")))
    digest = hashlib.sha256()
    for p in sorted(set(files)):
        digest.update(p.relative_to(root).as_posix().encode() + b"\0")
        # Normalize checkout line endings for reproducible Windows/Linux builds.
        data = p.read_bytes()
        digest.update(hashlib.sha256(data.replace(b"\r\n", b"\n")).digest())
    return digest.hexdigest()

if __name__ == "__main__":
    print(fingerprint(Path(__file__).resolve().parents[1]))
