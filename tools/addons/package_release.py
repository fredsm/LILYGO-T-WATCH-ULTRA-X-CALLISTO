#!/usr/bin/env python3
"""Build immutable signed .twp packages and a signed .twc catalog (OpenSSL 3)."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
from check_addon_manifest import validate_manifest
from check_addon_ui import validate_ui

MAX_PACKAGE = 512 * 1024
MAX_CATALOG = 32 * 1024


def ssl(*args, data=None):
    return subprocess.run(["openssl", *map(str, args)], input=data,
                          stdout=subprocess.PIPE, check=True).stdout


def public_key(key):
    public = ssl("pkey", "-in", key, "-pubout")
    description = ssl("pkey", "-pubin", "-text", "-noout", data=public)
    if b"ASN1 OID: prime256v1" not in description:
        raise ValueError("A P-256 signing key is required")
    return public


def frame(magic, payload, key, limit):
    body = magic + struct.pack("<I", len(payload)) + payload
    sig = ssl("dgst", "-sha256", "-sign", key, data=body)
    result = body + struct.pack("<H", len(sig)) + sig
    if not 8 <= len(sig) <= 80 or len(result) > limit:
        raise ValueError("Signed object exceeds size limit")
    return result


def unframe(raw, magic, public):
    if len(raw) < 10 or len(raw) > MAX_PACKAGE or raw[:4] != magic:
        raise ValueError("Invalid package frame")
    n = struct.unpack_from("<I", raw, 4)[0]
    if n > len(raw) - 10:
        raise ValueError("Invalid payload length")
    sig = struct.unpack_from("<H", raw, 8+n)[0]
    if not 8 <= sig <= 80 or len(raw) != 10+n+sig:
        raise ValueError("Invalid signature length")
    with tempfile.TemporaryDirectory() as td:
        p, s = Path(td)/"key.pem", Path(td)/"sig"
        p.write_bytes(public)
        s.write_bytes(raw[10+n:])
        ssl("dgst", "-sha256", "-verify", p, "-signature", s, data=raw[:8+n])
    return raw[8:8+n]


def valid_path(path):
    return len(path) <= 192 and all(
        len(p) <= 64 and re.fullmatch(r"[a-z0-9](?:[a-z0-9._-]*[a-z0-9_-])?", p)
        and not re.fullmatch(r"con|prn|aux|nul|com[1-9]|lpt[1-9]", p.split(".")[0])
        for p in path.split("/"))


def validate_files(files):
    if not 1 <= len(files) <= 64 or any(not valid_path(p) for p in files):
        raise ValueError("Invalid package paths or file count")
    if any(a.startswith(b+"/") for a in files for b in files):
        raise ValueError("File/directory collision")
    m = validate_manifest(files["manifest.json"])
    for t in [m, *m["tools"]]:
        if len(t["name"].encode("utf-8")) > 48:
            raise ValueError("Display names must fit 48 UTF-8 bytes")
    for t in m["tools"]:
        for field in ["entry", "ui", "icon"]:
            if field in t and not files.get(t[field]):
                raise ValueError(f"Missing/empty {field}: {t[field]}")
    abis = {t["abi"] for t in m["tools"] if t["runtime"] == "elf"}
    if len(abis) > 1:
        raise ValueError("One native ABI per package")
    return m


def pack(args):
    public_key(args.key)
    files = {}
    if args.directory.is_symlink():
        raise ValueError("Symlink root")
    total = 0
    for p in sorted(args.directory.rglob("*")):
        if p.is_symlink():
            raise ValueError(f"Symlink not allowed: {p}")
        if p.is_dir():
            continue
        if not p.is_file():
            raise ValueError(f"Not a regular file: {p}")
        path = p.relative_to(args.directory).as_posix()
        if not valid_path(path) or len(files) >= 64:
            raise ValueError(f"Invalid path or too many files: {path}")
        total += p.stat().st_size + len(path) + 6
        if total > MAX_PACKAGE:
            raise ValueError("Package exceeds size limit")
        files[path] = p.read_bytes()
    m = validate_files(files)
    for t in m["tools"]:
        if "ui" in t:
            validate_ui(files[t["ui"]])
        if t["runtime"] == "lua":
            source = files[t["entry"]]
            if not 1 <= len(source) <= 8192 or source.startswith(b"\x1b") or b"\x00" in source:
                raise ValueError("Lua entry must be nonempty text source of at most 8 KiB")
    payload = struct.pack("<H", len(files))
    for p, b in files.items():
        payload += struct.pack("<HI", len(p), len(b)) + p.encode("ascii") + b
    output = args.out / f"{m['id']}-{m['version']}.twp"
    publish(output, frame(b"TWP1", payload, args.key, MAX_PACKAGE))
    print(output)


def decode_files(payload):
    count = struct.unpack_from("<H", payload)[0]
    if not 1 <= count <= 64:
        raise ValueError("Invalid file count")
    files, pos = {}, 2
    for _ in range(count):
        n, size = struct.unpack_from("<HI", payload, pos)
        pos += 6
        if pos+n+size > len(payload):
            raise ValueError("Truncated package")
        path = payload[pos:pos+n].decode("ascii")
        pos += n
        if path in files:
            raise ValueError("Duplicate path")
        files[path] = payload[pos:pos+size]
        pos += size
    if pos != len(payload):
        raise ValueError("Trailing package bytes")
    return validate_files(files)


def publish(path, data):
    # Do not overwrite an immutable versioned artifact. Reuse already signed
    # bytes on subsequent catalog releases (ECDSA signatures are randomized).
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as f:
        f.write(data)


def version(s):
    return re.fullmatch(r"(0|[1-9][0-9]{0,4})(\.(0|[1-9][0-9]{0,4})){2}", s) and all(int(n) <= 65535 for n in s.split("."))


def catalog(args):
    public = public_key(args.key)
    if not version(args.release) or not 1 <= args.sequence <= 2**32-1:
        raise ValueError("Invalid release or sequence")
    if len(args.repository_id) > 96 or not re.fullmatch(r"[a-z][a-z0-9]*(?:-[a-z0-9]+)*(?:\.[a-z][a-z0-9]*(?:-[a-z0-9]+)*)+", args.repository_id):
        raise ValueError("Invalid repository ID")
    url = urlsplit(args.base_url)
    if url.scheme != "https" or not url.hostname or url.username or url.password or url.query or url.fragment:
        raise ValueError("HTTPS artifact base URL required")
    entries = []
    if len(args.packages) > 32:
        raise ValueError("Too many packages")
    for p in args.packages:
        with p.open("rb") as f:
            raw = f.read(MAX_PACKAGE+1)
        m = decode_files(unframe(raw, b"TWP1", public))
        if p.name != f"{m['id']}-{m['version']}.twp" or any(e["id"] == m["id"] for e in entries):
            raise ValueError("Incorrect filename or duplicate package")
        e = {k: m[k] for k in ("id", "name", "version", "sdk")}
        e.update(runtimes=sorted({t["runtime"] for t in m["tools"]}),
                 artifact=args.base_url.rstrip("/")+"/"+p.name,
                 bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
        if len(e["artifact"]) > 512:
            raise ValueError("Artifact URL too long")
        for t in m["tools"]:
            if t["runtime"] == "elf":
                e.update(target=t["target"], abi=t["abi"])
        entries.append(e)
    data = dict(catalog_version=1, repository_id=args.repository_id,
                release=args.release, sequence=args.sequence,
                packages=sorted(entries, key=lambda e: e["id"]))
    payload = json.dumps(data, separators=(",", ":"), ensure_ascii=False).encode()
    publish(args.out, frame(b"TWC1", payload, args.key, MAX_CATALOG))
    print(args.out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("pack")
    p.add_argument("directory", type=Path)
    p.add_argument("--key", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.set_defaults(run=pack)
    c = sub.add_parser("catalog")
    c.add_argument("packages", type=Path, nargs="*")
    c.add_argument("--repository-id", required=True)
    c.add_argument("--release", required=True)
    c.add_argument("--sequence", type=int, required=True)
    c.add_argument("--base-url", required=True)
    c.add_argument("--key", type=Path, required=True)
    c.add_argument("--out", type=Path, required=True)
    c.set_defaults(run=catalog)
    args = parser.parse_args()
    try:
        args.run(args)
    except Exception as exc:
        parser.exit(1, f"Packaging failed: {exc}\n")


if __name__ == "__main__":
    main()
