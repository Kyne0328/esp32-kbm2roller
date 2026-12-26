#!/usr/bin/env python3
"""Validate optional 4 MiB dual-slot OTA table before flashing."""
import argparse
import csv
from pathlib import Path

FLASH = 4 * 1024 * 1024

def verify(table, app=None):
    regions, slots = [], {}
    with Path(table).open(encoding="utf-8", newline="") as source:
        for row in csv.reader(source):
            if not row or row[0].strip().startswith("#"):
                continue
            if len(row) < 5:
                raise ValueError("invalid partition row")
            name, kind, subtype, offset, size = (x.strip() for x in row[:5])
            start, length = int(offset, 0), int(size, 0)
            if start < 0x9000 or length < 1 or start + length > FLASH:
                raise ValueError("partition outside 4 MiB flash: " + name)
            if kind == "app" and (start % 0x10000 or length % 0x10000):
                raise ValueError("unaligned app region: " + name)
            regions.append((start, start + length, name))
            if kind == "app" and subtype in ("ota_0", "ota_1"):
                slots[subtype] = length
    for previous, current in zip(sorted(regions), sorted(regions)[1:]):
        if previous[1] > current[0]:
            raise ValueError("overlap: " + previous[2] + " and " + current[2])
    if set(slots) != {"ota_0", "ota_1"} or len(set(slots.values())) != 1:
        raise ValueError("requires two equal OTA slots")
    if app is not None and Path(app).stat().st_size > min(slots.values()):
        raise ValueError("firmware image exceeds OTA slot")
    return min(slots.values())

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("table", type=Path)
    p.add_argument("--app", type=Path)
    args = p.parse_args()
    try:
        size = verify(args.table, args.app)
    except (ValueError, OSError) as exc:
        p.error(str(exc))
    print("OTA layout valid, each slot:", size)
