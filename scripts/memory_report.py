#!/usr/bin/env python3
"""Report linked ESP32-S3 static RAM, largest symbols, and map provenance."""
import argparse
import pathlib
import re
import subprocess

def classify(section):
    if section.startswith((".dram", ".iram", ".rtc")):
        return "internal"
    if section.startswith((".ext_ram", ".extram", ".psram")):
        return "external"
    return None

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("elf", type=pathlib.Path)
    parser.add_argument("--objdump", required=True)
    parser.add_argument("--map", type=pathlib.Path, required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if not args.map.is_file():
        parser.error("linker map missing")
    sections = subprocess.check_output([args.objdump, "-h", str(args.elf)], text=True)
    symbols = subprocess.check_output([args.objdump, "-t", "-C", str(args.elf)], text=True)
    totals = {"internal": 0, "external": 0}
    rows = []
    for line in sections.splitlines():
        fields = line.split()
        if len(fields) < 7 or not fields[0].isdigit():
            continue
        section = fields[1]
        group = classify(section)
        if group:
            size = int(fields[2], 16)
            totals[group] += size
            rows.append((section, size, group))
    # Static symbol sizes are useful for prioritizing migration. Ignore aliases
    # and do not sum symbol sizes (overlapping symbols are possible).
    largest = {}
    for line in symbols.splitlines():
        match = re.match(r"^([0-9a-fA-F]+)\s+.*?\s+(\.\S+)\s+([0-9a-fA-F]+)\s+(.+)$", line)
        if not match:
            continue
        address, section, size, name = match.groups()
        size = int(size, 16)
        if classify(section) == "internal" and size:
            largest.setdefault((address, section, size), name)
    if not totals["internal"]:
        raise SystemExit("No internal RAM sections recognized; check toolchain")
    report = ["# Firmware static RAM report", "",
              "Generated from the linked ELF section/symbol tables; the linker map is included separately.",
              "Includes linked instruction/data/RTC sections, not dynamic heap, task stacks or radio runtime allocations.",
              "", "| Region | Bytes | KiB |", "|---|---:|---:|"]
    for group, total in totals.items():
        report.append(f"| {group} | {total:,} | {total / 1024:.1f} |")
    report += ["", "## Linked sections", "", "| Section | Bytes | Region |", "|---|---:|---|"]
    for section, size, group in rows:
        report.append(f"| {section} | {size:,} | {group} |")
    report += ["", "## Largest internal RAM symbols", "", "| Bytes | Section | Symbol |", "|---:|---|---|"]
    for (_, section, size), name in sorted(largest.items(), key=lambda e: e[0][2], reverse=True)[:80]:
        report.append(f"| {size:,} | {section} | {name.replace('|', '&#124;')} |")
    args.out.write_text("\n".join(report) + "\n")
    print("\n".join(report[:10]))

if __name__ == "__main__":
    main()
