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

## Capturing directly from s3pad over BLE

The pad firmware now implements an opt-in 256-event ring buffer with two encrypted BLE characteristics: `f364140e-00b0-4240-ba50-05ca45bf8abc` (status/control) and `f364140f-00b0-4240-ba50-05ca45bf8abc` (records). The Windows app's Diagnostics page can start/stop, clear, and export JSONL. Each event uses the pad's `esp_timer_get_time()` lower 32 bits to timestamp **input received at the pad** and **reports accepted into TinyUSB's queue**. The exporter unwraps the 32-bit timestamp at rollover.

**Limitations:** The input stage is measured after UART reception, not at the input-host USB controller. The output stage is TinyUSB queue acceptance, not verified transmission at the Windows USB bus. Therefore these captures measure internal pad behavior, not true host-to-PC latency. USB delivery and physical source timestamps require further instrumentation. Captures can contain actual keystrokes: recording is disabled on boot and capture read/write requires BLE encryption. The retained ring overwrites older events when full.

## Privacy and physical confirmation

Recording actual keystrokes over a Just Works encrypted BLE session requires physical authorization. Hold GPIO `CONFIG_APP_TRACE_CONFIRM_GPIO` (default GPIO0) low while selecting **Start recording** in Diagnostics. The capture is bound to the initiating BLE connection, automatically cleared on disconnect, and readable for up to 120 seconds. A new recording clears the previous buffer. Record data is inaccessible to other connection handles. The user must export before disconnecting; changing BLE devices does not transfer capture ownership. Treat the exported JSONL as sensitive and delete it when no longer needed.

## Deterministic offline trace replay for regression tests

`scripts/replay_input_trace.py` reconstructs a canonical, zero-based JSONL
fixture from a previously recorded `physical` or `emitted` trace. Example:

```sh
python3 scripts/replay_input_trace.py trace.jsonl --stage physical --output physical-replay.jsonl
python3 scripts/analyze_input_trace.py comparison.jsonl --require-complete
```

The replay output preserves event order and inter-event microsecond delays.
It reuses the strict 32 MiB / 500,000-record validation limits from the trace
analyzer, detects out-of-order timestamps, and never sends USB, BLE or virtual
keyboard input. It can be checked into a first-party regression fixture and
replayed repeatedly in a native software test harness. For confidential
keystroke captures, store fixtures only in a restricted location, not Git.

**Not a hardware sequencer:** This tool does not inject captured events back
into the ESP32, and cannot validate bus delivery or timing without externally
synchronized physical measurements. The broader stored-playback roadmap
remains a separate supported-mode and hardware-verification task.

## Pad-resident native HID capture and single-pass replay

Separate from the offline trace fixture converter, the ESP32 pad has a RAM-only
recorder/replayer behind an encrypted BLE characteristic
`f3641415-00b0-4240-ba50-05ca45bf8abc`. The Windows Diagnostics page can
capture, stop, replay once, cancel or clear up to 128 physical input-state
samples or 5 seconds. Recording and playback both require the pad's physical
GPIO confirmation. Playback is disabled in XInput and raw HID proxy modes,
does not accept user-uploaded event streams, and interrupts on physical
input, lost UART/USB readiness, and BLE disconnect. An additional neutral
output is required before a new recording can begin.

It records mapper-side physical inputs after UART reception/native sensitivity
scaling; it does not measure USB-host interrupt timestamps or end-to-end
Windows application delivery. Playback timing is scheduled by the mapper
and still requires physical USB verification.
