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

The handshake is independent of the optional, implemented HID report proxy
described below. It is **not** Medius-protocol compatibility. Physical UART
loopback, USB enumeration and recovery validation remain outstanding.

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

## Optional two-interface report proxy

The `s3inputbc` physical USB host now selects up to **two compatible Full-Speed
HID interfaces**. Validated report descriptors (up to 1024 bytes each) are
forwarded over the acknowledged UART snapshot transport. A four-object FIFO
preserves descriptor and detach order; the `s3padbc` publishes a distinct USB
HID interface and IN endpoint for each accepted source. Topology changes require
USB re-enumeration. The bridge retains its own VID/PID.

Raw physical Input reports up to 64 bytes are forwarded to the corresponding
TinyUSB instance. Standard Output and Feature SET_REPORT (up to 64 bytes) travels
back to the physical source using bounded UART fragments and an independent
physical-host control task. Missing or invalid fragments are rejected.

Feature/Output GET_REPORT uses a correlated reverse UART request and bounded
physical class Get_Report call. Each reply carries a token, response status,
total length, fragment offset and bytes. The device replies with real physical
bytes or no data after a failed request or **180 ms** timeout; it never fabricates
vendor feature responses. Input GET_REPORT instead uses the latest accepted
report per HID instance/ID, retained in a bounded eight-entry cache.

If a raw source report cannot be forwarded (host queue exhaustion, oversized
input, pad queue overflow), a fault frame forces generic-HID USB
re-enumeration. A silent/lost input board also forces that fallback. Those
are fail-closed precautions, not proof of loss-free transport.

This is **bounded HID class forwarding**, not arbitrary USB duplication.
Non-HID functions, alternate configurations, bulk and isochronous endpoints,
manufacturer-specific drivers, and other vendor class requests are not
supported. Two physically tested HID interfaces do not establish Medius-level
feature parity. The supported report IDs, physical endpoint limits, operating
systems, and fail-closed recovery still need hardware verification.
