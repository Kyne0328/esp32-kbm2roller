#!/usr/bin/env python3
"""Deterministically reproduce a normalized HID trace fixture offline.

This tool never transmits or injects keyboard/mouse input.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
from analyze_input_trace import TraceError, load


def replay(events, stage="physical"):
    if stage not in ("physical", "emitted"):
        raise TraceError("invalid replay stage")
    selected = [(time, kind, value) for time, source, kind, value in events
                if source == stage]
    if not selected:
        raise TraceError("trace contains no events for selected stage")
    base = selected[0][0]
    # Analyzer guarantees nondecreasing timestamps for each stage.
    for time, kind, value in selected:
        row = {"timestamp_us": time - base, "stage": "physical", "kind": kind}
        if kind == "keyboard":
            modifiers, keys = value
            row.update(modifiers=modifiers, keys=list(keys))
        elif kind == "consumer":
            row["usage"] = value
        else:
            buttons, dx, dy, wheel = value
            row.update(buttons=buttons, dx=dx, dy=dy, wheel=wheel)
        yield row


def write_replay(source: Path, output: Path, stage="physical"):
    # Validate before writing and prohibit self-overwriting a source trace.
    if source.resolve() == output.resolve():
        raise TraceError("output must not overwrite input trace")
    result = list(replay(load(source), stage=stage))
    output.parent.mkdir(parents=True, exist_ok=True)
    temp = output.with_name(output.name + ".tmp")
    try:
        with temp.open("w", encoding="utf-8", newline="\n") as handle:
            for row in result:
                handle.write(json.dumps(row, separators=(",", ":")) + "\n")
        temp.replace(output)
    finally:
        temp.unlink(missing_ok=True)
    return len(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, help="validated input JSONL")
    parser.add_argument("--stage", choices=("physical", "emitted"),
                        default="physical")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        count = write_replay(args.trace, args.output, args.stage)
    except (TraceError, OSError) as exc:
        parser.error(str(exc))
    print(f"Saved {count} deterministic events to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
