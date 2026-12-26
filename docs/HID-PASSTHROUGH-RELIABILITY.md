# Native HID passthrough reliability

This document tracks the first compatibility and safety improvements in the existing two-ESP32-S3
bridge. It does not claim feature parity with Medius or transparent manufacturer-specific USB
passthrough.

## Report handling

- The USB input host preserves the last known keyboard state when a boot or report-mode keyboard
  sends an HID error/rollover frame (usage 0x01, 0x02, or 0x03).
- Truncated keyboard and mouse reports are rejected instead of manufacturing a zero key state,
  a mouse-button release, or a partial mouse delta.
- Unsupported report-mode keyboard formats (such as NKRO bitmaps without a key array) are
  rejected rather than silently translated into a released keyboard. Full NKRO support remains
  outstanding.
- When a USB keyboard or mouse disconnects, the existing per-device state cleanup still
  releases held inputs; link loss also clears input state.

## Buffered native mouse movement

- Pending passthrough mouse X/Y/wheel deltas use saturating 32-bit accumulation rather than
  undefined signed overflow under prolonged USB endpoint backpressure.
- The existing report queue subtracts only the delta accepted for transmission.
- This is ordinary HID reliability work; it is not descriptor cloning or traffic camouflage.

## Architecture and limits

The current split remains USB host (s3input) -> 921600-baud CRC-protected UART -> USB
device (s3pad). Native HID and XInput are separate output identities and mode changes
re-enumerate the USB device. Firmware configuration stays on the BLE link.

Not implemented: a Medius-compatible external injection API, dynamic peripheral descriptor and
feature-report proxying, USB-serial control port, native per-device HID report forwarding, or
game-specific automated strafing/recoil sequences. Those would require separate architecture,
security and hardware validation rather than a drop-in firmware flash.

## Regression checks

Run `scripts/test-native.sh` on a system with a C compiler to exercise
`tests/test_hid_report_parser.c` and the rest of the native host-side suite.
A full ESP-IDF firmware build and hardware-in-the-loop test are still required before flashing.
