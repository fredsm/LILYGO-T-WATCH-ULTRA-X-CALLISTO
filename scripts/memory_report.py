#!/usr/bin/env python3
"""Report linked ESP32-S3 static RAM, largest symbols, and map provenance."""
import argparse
import json
import pathlib
import re
import subprocess

def classify(section):
    if section.endswith(".dummy"):
        return "reservation"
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
    parser.add_argument("--profile", choices=["twatch_ultra", "twatch_ultra_addon_sdk"])
    args = parser.parse_args()
    if not args.map.is_file():
        parser.error("linker map missing")
    sections = subprocess.check_output([args.objdump, "-h", str(args.elf)], text=True)
    symbols = subprocess.check_output([args.objdump, "-t", "-C", str(args.elf)], text=True)
    totals = {"internal": 0, "external": 0, "reservation": 0}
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
    dram = sum(size for section, size, group in rows if group == "internal" and section.startswith(".dram"))
    iram = sum(size for section, size, group in rows if group == "internal" and section.startswith(".iram"))
    baseline = None
    exceeded = False
    if args.profile:
        config = json.loads((pathlib.Path(__file__).resolve().parents[1] / "config/memory_baselines.json").read_text())
        baseline = config["profiles"][args.profile]
        # Separate data and executable RAM to prevent a saving in one hiding
        # a regression in the other. Dummy aliases are not counted twice.
        exceeded = any(now > baseline[key] + baseline["growth_budget_bytes"]
                       for key, now in (("dram_bytes", dram), ("iram_bytes", iram)))
    report = ["# Firmware static RAM report", "",
              "Generated from the linked ELF section/symbol tables; the linker map is included separately.",
              "Includes linked instruction/data/RTC sections, not dynamic heap, task stacks or radio runtime allocations.",
              "Dummy linker reservations are separate; these may overlap linked instruction/data memory.",
              "", "| Region | Bytes | KiB |", "|---|---:|---:|"]
    for group, total in totals.items():
        report.append(f"| {group} | {total:,} | {total / 1024:.1f} |")
    report += ["", f"DRAM data/BSS: {dram:,} bytes; IRAM: {iram:,} bytes."]
    if baseline:
        report += [f"Baseline ({args.profile}): DRAM {baseline['dram_bytes']:,}; IRAM {baseline['iram_bytes']:,} bytes.",
                   f"Delta: DRAM {dram-baseline['dram_bytes']:+,}; IRAM {iram-baseline['iram_bytes']:+,} bytes.",
                   f"Growth limit per region: {baseline['growth_budget_bytes']:,} bytes; {'FAIL' if exceeded else 'PASS'}."]
    report += ["", "## Linked sections", "", "| Section | Bytes | Region |", "|---|---:|---|"]
    for section, size, group in rows:
        report.append(f"| {section} | {size:,} | {group} |")
    report += ["", "## Largest internal RAM symbols", "", "| Bytes | Section | Symbol |", "|---:|---|---|"]
    for (_, section, size), name in sorted(largest.items(), key=lambda e: e[0][2], reverse=True)[:80]:
        report.append(f"| {size:,} | {section} | {name.replace('|', '&#124;')} |")
    args.out.write_text("\n".join(report) + "\n")
    args.out.with_suffix(".json").write_text(json.dumps({
        "profile": args.profile, "totals": totals, "dram_bytes": dram,
        "iram_bytes": iram, "baseline": baseline, "regression": exceeded
    }, indent=2) + "\n")
    print("\n".join(report[:18]))
    if exceeded:
        raise SystemExit("Static RAM growth exceeds baseline budget; inspect report")

if __name__ == "__main__":
    main()
