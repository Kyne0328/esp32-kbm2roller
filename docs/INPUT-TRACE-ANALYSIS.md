# Deterministic input trace validation

Use `scripts/analyze_input_trace.py` to verify input captured at two clock-
synchronized boundaries: `physical` and `emitted`. The tool **never injects
or transmits input**; its output is an offline replay/analysis summary.

Input is UTF-8 newline-delimited JSON. For example:

```json
{"timestamp_us":0,"stage":"physical","kind":"keyboard","keys":[4],"modifiers":0}
{"timestamp_us":50,"stage":"emitted","kind":"keyboard","keys":[4],"modifiers":0}
{"timestamp_us":100,"stage":"physical","kind":"keyboard","keys":[],"modifiers":0}
{"timestamp_us":150,"stage":"emitted","kind":"keyboard","keys":[],"modifiers":0}
```

Run `python3 scripts/analyze_input_trace.py trace.jsonl --require-complete`.
Kinds are keyboard (absolute usages), consumer (single `usage`), and mouse
(absolute `buttons`, relative signed `dx/dy/wheel`). Reports identify
missing state transitions, extra reports, relative motion loss, and timing
distribution for matched observations.

**Important:** On-chip per-device capture, simultaneous synchronized clocks,
and PC-side USB output observation are **not yet integrated**. Recorded traces
must supply these boundaries. A trace without synchronized timestamps cannot
prove real transport latency. The on-device queues have bounded capacity and
may intentionally drop intermediate states during overflow to avoid stuck keys.
