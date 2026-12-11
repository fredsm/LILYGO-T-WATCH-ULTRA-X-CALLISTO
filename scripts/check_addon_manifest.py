#!/usr/bin/env python3
"""Development-only manifest contract checker, not an installer or trust validator."""

import argparse
import json
import re
from pathlib import Path

from jsonschema import Draft202012Validator

MAX_BYTES = 16 * 1024
SCHEMA = Path(__file__).resolve().parents[1] / "config/addons/manifest.v1.schema.json"


def _unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON key: {key}")
        result[key] = value
    return result


def _reject_constant(value):
    raise ValueError(f"Invalid JSON constant: {value}")


def _validate_component(component):
    if re.fullmatch(r"con|prn|aux|nul|com[1-9]|lpt[1-9]", component.split(".")[0]):
        raise ValueError(f"Reserved FAT name: {component}")


def _validate_name(name):
    if any(ord(char) < 32 or 127 <= ord(char) <= 159 or
           0xD800 <= ord(char) <= 0xDFFF for char in name):
        raise ValueError("Invalid display name")


def validate_manifest(raw):
    """Validate shape, IDs and lexical paths; never load referenced files."""
    if not 0 < len(raw) <= MAX_BYTES:
        raise ValueError("Manifest must be 1–16384 bytes")
    try:
        manifest = json.loads(raw.decode("utf-8"), object_pairs_hook=_unique_object,
                              parse_constant=_reject_constant)
    except (UnicodeError, RecursionError) as exc:
        raise ValueError("Invalid UTF-8 or JSON nesting") from exc
    schema = json.loads(SCHEMA.read_text(encoding="utf-8"))
    Draft202012Validator.check_schema(schema)
    validator = Draft202012Validator(schema)
    validator.validate(manifest)
    ids = set()
    # JSON Schema's $ accepts a final newline. Require exact tokens here.
    for number in manifest["version"].split("."):
        if not re.fullmatch(r"0|[1-9][0-9]{0,4}", number) or int(number) > 65535:
            raise ValueError("Version component outside 0–65535")
    if not re.fullmatch(r"[a-z][a-z0-9]*(?:-[a-z0-9]+)*(?:\.[a-z][a-z0-9]*(?:-[a-z0-9]+)*)+", manifest["id"]):
        raise ValueError("Invalid package ID")
    _validate_component(manifest["id"])
    _validate_name(manifest["name"])
    for tool in manifest["tools"]:
        ident = tool["id"]
        if not re.fullmatch(r"[a-z][a-z0-9]*(?:-[a-z0-9]+)*", ident):
            raise ValueError("Invalid tool ID")
        if ident in ids:
            raise ValueError(f"Duplicate tool ID: {ident}")
        ids.add(ident)
        _validate_component(ident)
        _validate_name(tool["name"])
        if "abi" in tool and not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._-]*", tool["abi"]):
            raise ValueError("Invalid ABI tag")
        if set(tool.get("permissions", [])) & {"maps.open", "maps.read", "maps.personal.read"}:
            if manifest["sdk"]["major"] != 1 or manifest["sdk"]["minor"] < 5:
                raise ValueError("Maps permissions require SDK 1.5")
        if "https_origins" in tool:
            if manifest["sdk"]["major"] != 1 or manifest["sdk"]["minor"] < 4 or "network.https" not in tool.get("permissions", []):
                raise ValueError("HTTPS origins require SDK 1.4 and network.https")
            for origin in tool["https_origins"]:
                match = re.fullmatch(r"https://([a-z0-9.-]+)(?::([1-9][0-9]{0,4}))?", origin)
                if not match or any(not re.fullmatch(r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?", part) for part in match[1].split(".")):
                    raise ValueError("Invalid HTTPS origin")
                if match[2] and (int(match[2]) == 443 or int(match[2]) > 65535):
                    raise ValueError("Invalid or noncanonical HTTPS origin port")
        for key in ("entry", "ui", "icon"):
            if key not in tool:
                continue
            for component in tool[key].split("/"):
                if not re.fullmatch(r"[a-z0-9](?:[a-z0-9._-]*[a-z0-9_-])?", component):
                    raise ValueError(f"Invalid path: {tool[key]}")
                _validate_component(component)
    return manifest


def main():
    from jsonschema.exceptions import ValidationError

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    args = parser.parse_args()
    try:
        with args.manifest.open("rb") as stream:
            manifest = validate_manifest(stream.read(MAX_BYTES + 1))
    except (OSError, ValueError, ValidationError) as exc:
        parser.exit(1, f"Invalid manifest: {exc}\n")
    print(f"Valid manifest shape: {manifest['id']} ({len(manifest['tools'])} tools)")
    print("Not an installation, signature, ABI or binary compatibility check.")


if __name__ == "__main__":
    main()
