#!/usr/bin/env python3
"""Offline T-Watch authenticated container utility (pip install cryptography)."""
import argparse
import getpass
import os
import struct
import sys
from pathlib import Path
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.exceptions import InvalidTag
import hashlib

MAGIC = b"TWENC\x01\0\0"
HEADER = struct.Struct(">8sB3xI16sQ")
CHUNK, TAG, ROUNDS = 4096, 16, 120000
MAX_PLAIN = CHUNK * (2**32 - 1)


def records(n):
    return max(1, (n + CHUNK - 1) // CHUNK)


def encoded_size(n):
    if not 0 <= n <= MAX_PLAIN:
        raise ValueError("Unsupported file size")
    return HEADER.size + n + records(n) * TAG


def derive(key, mode, salt):
    if mode == 0 and len(key) == 16:
        rounds = 1
    elif mode == 1 and 12 <= len(key) <= 128:
        rounds = ROUNDS
    else:
        raise ValueError("Invalid key length")
    return AESGCM(hashlib.pbkdf2_hmac("sha256", key, salt, rounds, 16))


def exact(f, n):
    b = f.read(n)
    if len(b) != n:
        raise ValueError("Truncated input")
    return b


def transform(src, dst, key, mode, decrypt):
    size = os.fstat(src.fileno()).st_size
    if decrypt:
        header = exact(src, HEADER.size)
        magic, stored_mode, rounds, salt, plain = HEADER.unpack(header)
        if (magic != MAGIC or stored_mode != mode or header[9:12] != b"\0"*3
                or rounds != (ROUNDS if mode else 1) or encoded_size(plain) != size):
            raise ValueError("Invalid or unsupported TENC container")
    else:
        plain = size
        encoded_size(plain)
        salt = os.urandom(16)
        header = HEADER.pack(MAGIC, mode, ROUNDS if mode else 1, salt, plain)
    aes = derive(key, mode, salt)
    if not decrypt:
        dst.write(header)
    remaining = plain
    for index in range(records(plain)):
        n = min(remaining, CHUNK)
        counter = struct.pack(">I", index)
        nonce, aad = salt[:8] + counter, header + counter
        if decrypt:
            output = aes.decrypt(nonce, exact(src, n + TAG), aad)
        else:
            output = aes.encrypt(nonce, exact(src, n), aad)
        if dst is not None:
            dst.write(output)
        remaining -= n
    if src.read(1):
        raise ValueError("Unexpected trailing content")


def convert(source, dest, key, mode, decrypt):
    # Verify all records before opening the plaintext destination.
    with open(source, "rb") as src:
        if decrypt:
            transform(src, None, key, mode, True)
            src.seek(0)
        # Exclusive creation: never truncate the source or replace a file.
        fd = os.open(dest, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        try:
            with os.fdopen(fd, "wb") as dst:
                transform(src, dst, key, mode, decrypt)
                dst.flush()
                os.fsync(dst.fileno())
        except BaseException:
            Path(dest).unlink(missing_ok=True)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["encrypt", "decrypt"])
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--raw-key", action="store_true", help="Prompt for 32 hexadecimal digits instead of a passphrase")
    args = parser.parse_args()
    try:
        prompt = "Raw key (32 hex digits): " if args.raw_key else "Passphrase: "
        entered = getpass.getpass(prompt)
        if args.operation == "encrypt" and entered != getpass.getpass("Confirm key/passphrase: "):
            raise ValueError("Keys do not match")
        key = bytes.fromhex(entered) if args.raw_key else entered.encode("utf-8")
        convert(args.source, args.destination, key, 0 if args.raw_key else 1, args.operation == "decrypt")
        print("Completed:", args.destination)
    except (ValueError, OSError, InvalidTag):
        print("Failed: wrong key, invalid file, or storage error. Existing files were not replaced.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
