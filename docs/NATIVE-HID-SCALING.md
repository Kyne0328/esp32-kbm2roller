# Native mouse axis scaling

Generic native HID supports independent per-profile X/Y mouse scaling, 25–400%,
default 100%. A six-byte BLE characteristic
`f3641413-00b0-4240-ba50-05ca45bf8abc` reads/writes version=1,
selected profile index, X-percent LE16, Y-percent LE16. Changes apply live;
**Save to device** persists them in the separate `native_axes_1` NVS key.

This is independent of Cyclone 2 XInput mouse-to-stick sensitivity. The scaler
preserves fractional relative counts across ticks and saturates on integer overflow,
so slow movement at below-100% gain is not rounded away. Resetting a profile resets
native X/Y to 100/100. Proxy raw reports, keyboard, buttons and wheel are unaffected.

Firmware compilation and native unit tests do not prove delivered USB reports or
hardware timing; validate on physical peripherals before release.
