# Optional UART backchannel: hardware and scope

ESP32-KK's main production build remains one-way: the USB input ESP32-S3
(GPIO4 TX) is wired to the USB pad ESP32-S3 (GPIO5 RX). A second wire is
**not present in the original documented wiring**.

For opt-in management negotiation, add a *second* crossover:
- input ESP32-S3 GPIO4 TX -> pad ESP32-S3 GPIO5 RX (existing wire).
- pad ESP32-S3 GPIO4 TX -> input ESP32-S3 GPIO5 RX (new wire).
- share ground and keep connections short. Never attach an output to another output.

Enable \`CONFIG_APP_LINK_BACKCHANNEL=y\` on **both** firmware builds and set:
- input \`CONFIG_APP_LINK_TX_GPIO=4\`, \`CONFIG_APP_LINK_RX_GPIO=5\`.
- pad \`CONFIG_APP_LINK_TX_GPIO=4\`, \`CONFIG_APP_LINK_RX_GPIO=5\`.

The option is intentionally **disabled in checked-in defaults**, so existing
hardware isn't affected. Flash both chips before evaluating the backchannel.

The management envelope is versioned and bounded:
- Existing CRC8 + sync + sequence framing is unchanged.
- Type 0x10 is a 4-byte capability request: version, op, request ID, reserved.
- Type 0x11 is a 5-byte reply: version, op, request ID, status, capability bits.
- Input-side probes every two seconds; device replies with supported mode bits.
- Wrong versions, IDs, commands, lengths, or CRCs are rejected.
- No request can inject input or switch USB mode.

This is a **functional compatibility handshake**, not complete bidirectional
USB descriptor transfer or Medius-protocol compatibility. Frame fragmentation,
acknowledged transfers, USB control forwarding, and real hardware loopback
remain separately required before claiming transparent USB proxy support.

## Standard keyboard LED output forwarding

The optional backchannel forwards Windows standard one-byte keyboard LED output
reports (Caps Lock / Num Lock / Scroll Lock and other standard LED bits) from the
native USB device to attached **boot-protocol keyboards** through a queued
reverse UART frame. The physical host uses the ESP-IDF HID Set_Report API in its
own worker task. The generic native HID output callback never directly blocks
on USB host control traffic.

Report-protocol keyboards with nonstandard LED output layouts are explicitly
excluded until their Output report descriptors are parsed. This does **not**
constitute arbitrary feature-report or vendor-specific USB control proxying.

## Acknowledged input-board OTA relay

The optional `s3padota2` ↔ `s3inputota` pair sends OTA commands as reverse UART type 0x50 and bounded data chunks as type 0x51. The input board sends a correlated success/error acknowledgment and 20-byte image-update status over the ordinary forward UART as type 0x52. Each desktop BLE write waits for the matching UART acknowledgement. Target selection is explicit, and both boards require their own physical confirmation button when their firmware is updated.

## Report-protocol Output and Feature SET_REPORT

The generic one-interface HID proxy now forwards standard HID Output and Feature SET_REPORT data (up to 64 bytes) from TinyUSB callbacks to the selected physical source through bounded reverse UART fragments. The input-host firmware reassembles them and uses the HID host class Set_Report API from a separate worker task; TinyUSB callbacks do not wait for control requests. The source address, interface, transaction token, report ID, type and fragment offset must match. Missing fragments are discarded rather than applied to the wrong peripheral.

The Windows HID GET_REPORT control path still requires a future asynchronous USB-control class driver for transparent vendor-feature parity; TinyUSB's standard synchronous callback cannot simply block waiting on inter-chip UART. Thus the proxy supports standard HID report maps with bounded input and output, but does not guarantee arbitrary vendor USB driver compatibility.

## Standard HID GET_REPORT (Input) cache

The native HID proxy retains a bounded cache of the eight most recently used physical Input report IDs that have been successfully queued to TinyUSB. Standard synchronous Windows HID GET_REPORT(Input) requests can return the latest cached report immediately. An unknown report ID or non-Input request is rejected rather than fabricating a value. The cache is cleared when the physical descriptor changes or detaches.

Feature GET_REPORT remains unsupported: forwarding a synchronous control request to the physically connected peripheral would require a redesigned asynchronous USB control transfer path; responding with a stale or fabricated vendor feature report is unsafe. Thus the proxy is a functional **single standard HID interface** backend but is **not** arbitrary transparent peripheral emulation.
