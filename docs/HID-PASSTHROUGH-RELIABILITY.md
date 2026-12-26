# Native HID passthrough reliability

This document tracks the first compatibility and safety improvements in the existing two-ESP32-S3
bridge. It does not claim feature parity with Medius or transparent manufacturer-specific USB
passthrough.

## Report handling

- The USB input host preserves the last known keyboard state when a boot or report-mode keyboard
  sends an HID error/rollover frame (usage 0x01, 0x02, or 0x03).
- Truncated keyboard and mouse reports are rejected instead of manufacturing a zero key state,
  a mouse-button release, or a partial mouse delta.
- Common contiguous NKRO keyboard bitmaps are decoded into the bridge's existing six-key
  output. More than six simultaneous keys are refused rather than silently dropped.
  Unknown vendor-specific descriptors still require additional support.
- When a USB keyboard or mouse disconnects, the existing per-device state cleanup still
  releases held inputs; link loss also clears input state.

## Buffered native mouse movement

- Standard native HID mouse X/Y uses signed 16-bit relative deltas, reducing report splitting
  compared with the previous 8-bit output. Wheel movement remains signed 8-bit.
- Pending passthrough mouse X/Y/wheel deltas use saturating 32-bit accumulation rather than
  undefined signed overflow under prolonged USB endpoint backpressure.
- The existing report queue subtracts only the delta accepted for transmission.
- This is ordinary HID reliability work; it is not descriptor cloning or traffic camouflage.

## Architecture and limits

The current split remains USB host (s3input) -> 921600-baud CRC-protected UART -> USB
device (s3pad). Native HID and XInput are separate output identities and mode changes
re-enumerate the USB device. Firmware configuration stays on the BLE link.

The optional two-wire proxy now forwards up to two bounded physical HID
report interfaces, including raw input and standard Output/Feature
SET_REPORT and GET_REPORT. This is separate from the generic native HID
merging path, the native movement-action engine, and Cyclone 2 XInput.
It is **not** arbitrary vendor driver identity cloning. A USB-serial input
injection port, non-HID configurations and arbitrary USB class requests
remain out of scope.

## Regression checks

Run `scripts/test-native.sh` on a system with a C compiler to exercise
`tests/test_hid_report_parser.c` and the rest of the native host-side suite.
A full ESP-IDF firmware build and hardware-in-the-loop test are still required before flashing.


## Physical media keys (Consumer Control)

Passthrough accepts standard USB HID Consumer Control **16-bit array** reports and common
one-bit media-key bitmaps (Volume Up/Down, Play/Pause, etc.). Only physical input
from the USB host is forwarded. The input host merges interfaces, sends the held
consumer usage over the existing CRC-checked UART link (frame type 0x05), and
the USB device exposes a third HID report ID in native keyboard/mouse mode.
A usage of zero releases the media key. The state is repeated on keepalive and
cleared when the keyboard/consumer class disappears or the link watchdog expires.

Limitations: one consumer usage at a time; simultaneous distinct usages are
rejected for bitmap devices. Unrecognized vendor-specific media protocols are
not supported. Media inputs are not translated to XInput button automation.
