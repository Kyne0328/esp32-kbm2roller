#!/usr/bin/env python3
"""Offline physical-versus-emitted HID transition analyzer (no input injection)."""
import argparse
import json
import statistics
from collections import defaultdict
from pathlib import Path

MAX_BYTES = 32 * 1024 * 1024
MAX_RECORDS = 500000

class TraceError(ValueError):
    pass

def bounded(value, low, high, label):
    if type(value) is not int or not low <= value <= high:
        raise TraceError(f"invalid {label}: {value!r}")
    return value

def decode(record, line):
    if not isinstance(record, dict):
        raise TraceError(f"line {line}: object required")
    stage = record.get("stage")
    kind = record.get("kind")
    if stage not in ("physical", "emitted") or kind not in ("keyboard", "mouse", "consumer"):
        raise TraceError(f"line {line}: invalid stage or kind")
    t = bounded(record.get("timestamp_us"), 0, 2**63 - 1, "timestamp")
    if kind == "keyboard":
        keys = record.get("keys")
        if not isinstance(keys, list) or len(keys) > 6:
            raise TraceError(f"line {line}: invalid key list")
        keys = [bounded(k, 4, 255, "HID usage") for k in keys]
        if len(set(keys)) != len(keys):
            raise TraceError(f"line {line}: duplicate keys")
        value = (bounded(record.get("modifiers", 0), 0, 255, "modifiers"), tuple(sorted(keys)))
    elif kind == "consumer":
        value = bounded(record.get("usage"), 0, 1023, "consumer usage")
    else:
        value = (
            bounded(record.get("buttons", 0), 0, 31, "buttons"),
            bounded(record.get("dx", 0), -32768, 32767, "dx"),
            bounded(record.get("dy", 0), -32768, 32767, "dy"),
            bounded(record.get("wheel", 0), -128, 127, "wheel"),
        )
    return t, stage, kind, value

def load(path):
    path = Path(path)
    if path.stat().st_size > MAX_BYTES:
        raise TraceError("file exceeds 32 MiB")
    events = []
    last = defaultdict(lambda: -1)
    with path.open(encoding="utf-8") as file:
        for line_num, line in enumerate(file, 1):
            if not line.strip():
                continue
            if len(events) >= MAX_RECORDS:
                raise TraceError("trace exceeds record limit")
            try:
                event = decode(json.loads(line), line_num)
            except json.JSONDecodeError as exc:
                raise TraceError(f"line {line_num}: malformed JSON") from exc
            t, stage, _, _ = event
            if t < last[stage]:
                raise TraceError(f"line {line_num}: timestamp went backward")
            last[stage] = t
            events.append(event)
    return events

def transitions(events, stage, kind):
    states = []
    prev = None
    for time, source, event_kind, value in events:
        if source != stage or event_kind != kind:
            continue
        state = value[0] if kind == "mouse" else value
        if state != prev:
            states.append((time, state))
            prev = state
    return states

def report(events):
    result = {"schema": 1, "records": len(events), "classes": {}}
    for kind in ("keyboard", "mouse", "consumer"):
        src = transitions(events, "physical", kind)
        dst = transitions(events, "emitted", kind)
        latencies = []
        consumed = set()
        start = 0
        missing = 0
        for when, state in src:
            found = False
            for idx in range(start, len(dst)):
                output_when, output_state = dst[idx]
                if output_state == state and output_when >= when:
                    latencies.append(output_when - when)
                    consumed.add(idx)
                    start = idx + 1
                    found = True
                    break
            if not found:
                missing += 1
        data = {"physical": len(src), "emitted": len(dst),
                "matched": len(latencies), "missing": missing,
                "extra": len(dst) - len(consumed)}
        if latencies:
            delays = sorted(latencies)
            data["latency_us"] = {"median": statistics.median(delays),
                                  "p95": delays[(95 * (len(delays) - 1)) // 100],
                                  "max": delays[-1]}
        if kind == "mouse":
            values = {}
            for idx, axis in enumerate(("dx", "dy", "wheel"), 1):
                values[axis] = (sum(v[idx] for _, stage, k, v in events
                                    if stage == "physical" and k == "mouse")
                                - sum(v[idx] for _, stage, k, v in events
                                      if stage == "emitted" and k == "mouse"))
            data["relative_delta_error"] = values
        result["classes"][kind] = data
    result["passed"] = all(v["missing"] == 0 for v in result["classes"].values())
    result["passed"] &= all(v == 0 for v in result["classes"]["mouse"]["relative_delta_error"].values())
    return result

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--require-complete", action="store_true")
    args = parser.parse_args()
    try:
        outcome = report(load(args.file))
    except (TraceError, OSError) as exc:
        parser.error(str(exc))
    print(json.dumps(outcome, indent=2))
    return int(args.require_complete and not outcome["passed"])

if __name__ == "__main__":
    raise SystemExit(main())
