# ESP32-KK Release and Hardware Validation Matrix

**Status:** Automated firmware and desktop builds protect compile/codec wiring,
but no GitHub Actions job has physical ESP32 boards, powered USB hubs, or a
Windows USB protocol analyzer. A green build cannot establish USB compatibility
or device-side timing performance.

## Automated release gates

- Native C suite: parser rollover and malformed reports, merging, USB
  transition FIFO, backchannel envelope, descriptor validation, movement actions.
- Python suite: input trace reconstruction, OTA partition fit/overlap,
  calibration and input statistics.
- Firmware builds: six original variants plus s3inputbc/s3padbc (opt-in
  backchannel feature compile) and s3padota (optional OTA partition compile).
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

A full transparent descriptor/control-request USB proxy and integrated per-device
capture remain distinct roadmap deliverables, not provided by the current generic
passthrough backend.

- Optional two-board OTA delivery: initial wired flash of `s3padota2` and `s3inputota`; physically authorize target board; upload, validate SHA-256 and ESP-IDF image, restart the target, verify rollback across interrupted uploads or invalid boot attempts. Not yet hardware validated.
