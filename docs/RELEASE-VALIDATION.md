# ESP32-KK Release and Hardware Validation Matrix

**Status:** Automated firmware and desktop builds protect compile/codec wiring,
but no GitHub Actions job has physical ESP32 boards, powered USB hubs, or a
Windows USB protocol analyzer. A green build cannot establish USB compatibility
or device-side timing performance.

The step-by-step profile reboot and cross-device release criteria live in
[PROFILE-PERSISTENCE-GATE.md](PROFILE-PERSISTENCE-GATE.md).

## Automated release gates

- Native C suite: parser rollover and malformed reports, merging, USB
  transition FIFO, backchannel envelope, descriptor validation, movement actions.
- Python suite: input trace reconstruction and deterministic offline replay, OTA partition fit/overlap,
  calibration and input statistics.
- Firmware builds: all 11 repository variants, including both sides of the
  two-wire HID proxy and OTA variants. A successful build publishes a
  per-variant GitHub Actions artifact with app, bootloader, partition table,
  and flashing metadata. These files are **build outputs**, not certified
  hardware-ready flashes; flash the matching role and partition layout
  only after confirming the board and wiring.
- Windows config app: Rust format and compile, frontend JS checks, packaging.
- USB descriptor inspection on all s3pad variants.

## Hardware-in-the-loop acceptance tests (not yet run)

| Scenario | Measurement / acceptance target |
|---|---|
| Keyboard + mouse through powered USB hub | Every physical press/release observed in native HID mode; no stuck keys |
| Burst faster than 1 kHz mapper | Preserve ordered edges; count and report any safety overflow |
| USB busy for 5/50/250 ms | Key edge order, bounded queue recovery, cumulative mouse motion |
| Two physical keyboards with same key held | Unplug one; other retains ownership |
| Mouse and consumer media button held during unplug | Release explicitly and deterministically |
| Host Windows sleep/wake, cold restart, reboot | Both USB identities enumerate and recover |
| UART line corruption and power loss | CRC rejects invalid frames; watchdog clears stale inputs |
| Bidirectional UART 2-wire cross-over | Reply IDs match, missing replies time out, ordinary HID unaffected |
| Descriptor stress fixtures and real diverse peripherals | Unsupported reports diagnosed; no fabricated input |
| BLE disconnect during profile timing write | Readback / rollback and NVS persistence after reconnection |
| OTA image validation and interrupted update | Bootloader rollback proven with physical power cycling |
| 1/6/24 hour soak with instrumentation | Stable heap, no stuck inputs, USB error counters explain losses |

Record the actual device models, firmware commit, firmware settings, Windows
version, USB hub, raw traces, and test timestamps for each run. Calibrate
synchronized clocks if claiming input-to-USB end-to-end latency.

No feature is considered **hardware validated** until its corresponding
scenario passes on the user's physical setup. Automated checks establish
only compile and deterministic fixture behavior.

## Release decision

- **Build candidate:** all automated checks green.
- **Hardware candidate:** representative physical tests complete.
- **Production-ready:** end-to-end recovery, control protocol, USB compatibility,
  update rollback, and trace/timing claims independently verified.

Bounded two-interface HID report proxying and RAM-only native-HID diagnostic
capture/replay are implemented as **optional, separate subsystems**. Arbitrary
vendor-transparent USB configuration/endpoint cloning is not implemented and
is not claimed as part of the generic native HID backend.

- Optional two-board OTA delivery: initial wired flash of `s3padota2` and `s3inputota`; physically authorize target board; upload, validate SHA-256 and ESP-IDF image, restart the target, verify rollback across interrupted uploads or invalid boot attempts. Not yet hardware validated.

## December 27, 2026 source and artifact audit

The opt-in native axis scaling subsystem has isolated host-side tests and
device-backed BLE settings, but has not yet passed physical mouse testing.
Offline replay reconstructs deterministic JSONL fixtures without sending
input. Separate **pad-resident** capture/replay now records at most 128
physical native-HID states or 5 seconds and plays once after encrypted BLE
and local GPIO confirmation, with neutral release and interruption checks.

The reference Medius v3.5.1 binaries were inspected statically; see
[MEDIUS-FIRMWARE-REFERENCE.md](MEDIUS-FIRMWARE-REFERENCE.md).
A referenced firmware feature is not considered implemented here unless it
exists in ESP32-KK source and is covered by an appropriate acceptance test.

**Still open:** arbitrary non-HID vendor USB configuration forwarding,
synchronized physical-host-to-Windows latency measurements, and full
hardware-based compatibility, backpressure, recovery and OTA testing.
Bounded HID GET_REPORT and two-HID forwarding compile but cannot establish
physical feature compatibility or end-to-end timing until tested on boards.

## Original HID peripheral identity (software feature, hardware gate open)

The source-verified original-HID identity path is optional, and is only offered
when the selected proxied HID interfaces belong to one physical USB device.
Its device-side metadata codec has native tests and malformed-identity guards.
The Windows client can opt in over encrypted BLE and inspect VID/PID eligibility.
It is **not** arbitrary vendor USB device cloning and does not claim that
vendor software recognizes every peripheral. Actual drivers, physical report
transactions and USB descriptor enumeration remain release acceptance tests.

## Loader-style native HID movement validation gate (software + hardware)

Software regression: `tests/test_movement_loader.c` checks physical-held WASD,
chord activate/release, four/eight direction transitions, FPS pulse boundaries,
trigger/output-key reuse, Escape cancellation, SOCD neutral/last-input priority
and release recovery. `tests/test_profile_persistence.c` checks the separate
FPS/action policy NVS record survives only an explicit Save; resetting a
separate profile does not commit another profile's pending changes.

On physical hardware, use a USB HID event capture at the PC boundary to verify
2-ms press pulses at 60, 120, 140, 165, 200, 240, 300 and 360 FPS targets.
Record **actual host report timestamps**, not only the mapper's time.
Test initial W/A/S/D physically held, diagonal changes, simultaneous opposite
presses, lost UART connection, USB re-enumeration and report-queue saturation.
Reject production signoff if any release is lost, a physical held key remains
incorrect after cancellation, output reports are missing, or actual USB
intervals exceed the specified tolerance. No game success or broad FPS
compatibility should be claimed from firmware-only tests.
