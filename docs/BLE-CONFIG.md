# BLE Configuration Protocol

The USB pad firmware can expose a small Bluetooth LE service for runtime configuration while its
USB-C connection remains an ordinary Xbox 360 XInput device. BLE carries settings and telemetry
only; game input still travels over the existing USB/UART path.

## Service

| Purpose | UUID |
|---|---|
| Service | `f3641400-00b0-4240-ba50-05ca45bf8abc` |
| Device info | `f3641401-00b0-4240-ba50-05ca45bf8abc` |
| Selected profile tuning | `f3641402-00b0-4240-ba50-05ca45bf8abc` |
| Selected profile bindings | `f3641403-00b0-4240-ba50-05ca45bf8abc` |
| Control | `f3641404-00b0-4240-ba50-05ca45bf8abc` |
| Motion tuning (protocol v2) | `f3641406-00b0-4240-ba50-05ca45bf8abc` |
| Angular variation (protocol v3) | `f3641407-00b0-4240-ba50-05ca45bf8abc` |
| Radial variation (protocol v4) | `f3641408-00b0-4240-ba50-05ca45bf8abc` |
| Telemetry | `f3641405-00b0-4240-ba50-05ca45bf8abc` |

All multi-byte integers are little-endian. Writable payloads are 20 bytes or less, so the
protocol does not depend on negotiating an ATT MTU larger than the BLE default.

## Device info (read, 20 bytes)

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 1 | protocol version |
| 1 | 1 | profile count |
| 2 | 1 | active profile index |
| 3 | 1 | profile currently selected for editing |
| 4 | 1 | flags: bit 0 unsaved runtime edits, bit 1 telemetry supported |
| 5 | 1 | telemetry rate in Hz |
| 6 | 2 | profile schema version |
| 8 | 12 | zero-padded firmware version string |

## Profile tuning (read/write, 20 bytes)

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 1 | profile index |
| 1 | 1 | bit 0 WASD smoothing enabled |
| 2 | 2 | WASD attack ms |
| 4 | 2 | WASD release ms |
| 6 | 1 | Left-Alt walk magnitude % |
| 7 | 2 | mouse sensitivity divisor |
| 9 | 2 | mouse EMA ms |
| 11 | 1 | radial response curve strength % |
| 12 | 1 | ADS sensitivity % |
| 13 | 2 | ADS blend ms |
| 15 | 1 | wheel-up target button, 0 disables |
| 16 | 1 | wheel-down target button, 0 disables |
| 17 | 2 | wheel pulse ms |
| 19 | 1 | reserved |

Writes update RAM immediately. They do not write flash.

## Bindings (read/write, 15 bytes)

Byte 0 is the profile index. Bytes 1-14 are target controller numbers for these fixed source
inputs, in order:

1. Mouse 1
2. Mouse 2
3. Mouse 3
4. Mouse 4
5. Mouse 5
6. Space
7. Left Shift
8. Left Ctrl
9. E
10. Q
11. R
12. F
13. Tab
14. Esc

Target 0 disables the mapping. Targets 1-12 use the same controller numbering documented in
[INPUT-PROFILES.md](INPUT-PROFILES.md).

## Control (write, 1-2 bytes)

| Command | Payload | Meaning |
|---:|---|---|
| `0x01` | command, profile | select which profile the read/write characteristics edit |
| `0x02` | command, profile | make a profile active; only the selected index is persisted |
| `0x03` | command | save all current profiles and the active index to NVS |
| `0x04` | command | reset the selected profile to compiled firmware defaults and save |
| `0x05` | command | reset every profile to compiled defaults and save |

## Telemetry (read/notify, 16 bytes)

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 1 | protocol version |
| 1 | 1 | active profile index |
| 2 | 1 | LX, signed int8 |
| 3 | 1 | LY, signed int8 |
| 4 | 1 | RX, signed int8 |
| 5 | 1 | RY, signed int8 |
| 6 | 2 | raw mouse DX, signed int16 |
| 8 | 2 | raw mouse DY, signed int16 |
| 10 | 2 | filtered mouse X, signed int16 |
| 12 | 2 | filtered mouse Y, signed int16 |
| 14 | 1 | current ADS multiplier % |
| 15 | 1 | flags: bit 0 stick saturation, bit 1 USB passthrough |

The default telemetry notification rate is 20 Hz. It is intentionally decoupled from the 1 kHz
mapper and USB report loop.

## Persistence model

Compiled Kconfig values are factory defaults. Once profiles are saved from the desktop app, the
runtime profile blob in NVS becomes the persisted user configuration. **Reset profile** or
**Reset all** restores the currently compiled defaults.

Changing a slider in the app changes RAM immediately. Closing the app without pressing
**Save to device** leaves those values active only until the ESP32 restarts.

## Security scope

Protocol version 1 is a local configuration channel and does not carry credentials, files or
game input. Its GATT characteristics are not application-authenticated. Keep
`APP_BLE_CONFIG=n` if the device will be used in an environment where nearby BLE clients must
not be able to change controller settings. A future protocol revision can add authenticated
pairing without changing the USB controller path.

## Motion tuning extension (BLE protocol v2)

The original 20-byte settings and 15-byte bindings characteristic remain
unchanged. Protocol v2 exposes a separate 11-byte encrypted-write characteristic:

| Offset | Field | Encoding |
|---|---|---|
| 0 | Profile index | u8, 0..2 |
| 1 | WASD steering model | u8, 0 timed arc, 1 spring/speed limit |
| 2–3 | Turn duration | u16 LE, 0..320 ms |
| 4 | Easing blend | u8, 0 linear through 100 smoothstep |
| 5–6 | Maximum turning rate | u16 LE, 90..1440 degrees/second |
| 7–8 | Spring response | u16 LE, 15..240 milliseconds |
| 9–10 | Radial speed | u16 LE, full-stick units/second × 100 (100..1200) |

The Windows app reads this characteristic only when available. Protocol v1
firmware still supports the older settings and mapping controls, while newer
controls are disabled when their characteristic is absent.

## Angular variation extension (BLE protocol v3)

Protocol v3 exposes a separate 9-byte encrypted-write characteristic:

| Offset | Field | Encoding |
|---|---|---|
| 0 | Profile index | u8, 0..2 |
| 1–2 | Opening angular variation | u16 LE, hundredths of a degree |
| 3–4 | Opening settle time | u16 LE, milliseconds |
| 5–6 | Held angular drift | u16 LE, hundredths of a degree |
| 7–8 | Angular drift goal pace | u16 LE, milliseconds |

These values affect the real left-stick report path when WASD smoothing is
enabled. Raw WASD remains unmodified.

## Radial variation extension (BLE protocol v4)

Protocol v4 uses the original range-sampling semantics documented below. Protocol v5 keeps the
same 9-byte characteristic layout but changes how those fields are interpreted by the measured
left-stick model.

Protocol v4 adds another 9-byte encrypted-write characteristic:

| Offset | Field | Encoding |
|---|---|---|
| 0 | Profile index | u8, 0..2 |
| 1 | Normal movement minimum radius | u8 percent |
| 2 | Normal movement maximum radius | u8 percent |
| 3 | Left-Alt walk minimum radius | u8 percent |
| 4 | Left-Alt walk maximum radius | u8 percent |
| 5–6 | Held radius drift | u16 LE, hundredths of a percentage point |
| 7–8 | Held radius goal pace | u16 LE, milliseconds |

Each new smoothed WASD direction samples a radius inside the active normal or
walk range. While held, the output eases toward nearby radius goals and remains
clamped inside that range. Releasing keeps the last radial scale while the
steering model returns to exact zero, preventing an outward jump on key-up.

The default smoothed ranges are 60–100% for normal movement and 20–45% for
Left-Alt walking, with ±1.50 percentage points of held-radius drift and a
650 ms radial goal pace. The legacy `walk_percent` field remains the fixed walk
magnitude for Raw mode.

## Measured radial semantics (BLE protocol v5 / profile schema v7)

Protocol v5 keeps the radial characteristic byte-for-byte compatible, but the runtime semantics
are now measurement-driven:

- normal movement targets the configured normal maximum radius (100% by default);
- normal held radial drift is disabled by default because repeated run captures remained saturated;
- `walk_percent` is the smoothed walk baseline as well as Raw-mode walk magnitude;
- walk min/max fields are safety clamps around that baseline rather than a per-move sampling range;
- held radial drift applies to walking only and defaults to ±2.00 percentage points;
- measured defaults use 110 ms attack, 6.50° opening variation and 200 ms opening settling;
- turn-radius pull-in remains 0%.

Saved v6 profiles migrate to schema v7 without changing manually tuned values. Values that still
match the previous compiled defaults are upgraded to the measured defaults. Older v5/v4/v3
migrations remain supported, and older NVS keys are left intact for recovery.

The BLE settings characteristic and all writable control/configuration
characteristics require an encrypted BLE link; first-time Just Works pairing
still does not authenticate the owner's identity.


## Transport diagnostics (optional, read-only)

Current firmware exposes characteristic `f3641409-00b0-4240-ba50-05ca45bf8abc`.
Read-only, 20-byte diagnostics payload (schema version 1):

| Offset | Field | Encoding |
|---|---|---|
| 0 | Diagnostic schema | 1 |
| 1 | Flags | bit0 link alive, bit1 HID passthrough, bit2 USB mounted, bit3 link configured |
| 2–5 | Received inter-chip frames | u32 little-endian, wrapping |
| 6–9 | Invalid inter-chip CRC frames | u32 little-endian, wrapping |
| 10–13 | Inter-chip sequence gap events | u32 little-endian, wrapping |
| 14–15 | Link watchdog expirations | u16 little-endian, saturating |
| 16–17 | USB reports queued | u16 little-endian, saturating |
| 18–19 | USB endpoint busy events | u16 little-endian, saturating |

The existing BLE configuration protocol remains v5. Older firmware lacks this optional
characteristic and the desktop app displays an upgrade notice. The app reads it at most
once every three seconds while the Diagnostics view is visible. Counts are best-effort
snapshots, not throughput measurements; `queued` and `busy` saturate at 65535 and should
not be treated as continuously updated rates.

This interface is for configuration and telemetry, not an external input command transport.


## Physical input-side USB diagnostics

Firmware additionally exposes optional read-only characteristic
`f364140a-00b0-4240-ba50-05ca45bf8abc` as a 12-byte binary value,
which the desktop app reads together with Transport Health.

| Byte offset | Value |
|---|---|
| 0 | Host diagnostic schema version, currently 1 |
| 1 | Bit 0: fresh input-side summary available |
| 2 | Connected physical HID interface count |
| 3 | Reserved |
| 4-5 | Host HID input reports, u16 saturating |
| 6-7 | Reports not handled by the bridge, u16 saturating |
| 8-9 | HID transfer errors, u16 saturating |
| 10-11 | Last summary age in milliseconds, u16 saturating |

The physical input ESP32 sends a metadata-only summary over existing CRC-checked
UART once per second (link frame type 0x06, eight-byte payload).
No raw key presses, pointer trajectories, or external control commands are
transmitted by this diagnostics pathway. The input board and radio configuration
are unchanged. The output becomes stale after three seconds without a fresh
summary. Reports not handled may include intentional vendor-specific HID inputs,
and are not necessarily malformed USB traffic.

## Native movement-action keybinds (optional, writable)

Firmware with `CONFIG_APP_NATIVE_MOVEMENT_ACTIONS=y`, `APP_USB_PAD=y`, and native
passthrough enabled advertises GATT characteristic
`f364140b-00b0-4240-ba50-05ca45bf8abc`.

The value is **8 bytes** (version 1) and can be read and written over an
encrypted BLE link:

| Offset | Field | Encoding |
|---:|---|---|
| 0 | Schema version | Must be `1` |
| 1 | Profile index | 0 Raw, 1 FPS, 2 Precision |
| 2 | Master enable | `0` disabled, `1` enabled |
| 3 | Tap Strafe binding | HID usage or special value |
| 4 | Neo Strafe binding | HID usage or special value |
| 5 | Bunny Hop binding | HID usage or special value |
| 6 | Superglide binding | HID usage or special value |
| 7 | Mantle Jump binding | HID usage or special value |

Bindings are physical USB HID keyboard usages, `0x00` for unbound, `0x80`
for Mouse 4, or `0x81` for Mouse 5. Multiple actions cannot share the same
nonzero binding; WASD, Space, and Escape are reserved to keep physical movement
and cancellation reliable. Writes update the selected profile in RAM immediately
and set the existing unsaved flag. **Save to device** stores action mappings
together with the existing profile data, under a separate NVS key
`action_keys_1`, preserving the version-8 analog profile schema.

The characteristic is intentionally absent on unsupported firmware. The Windows
app treats it as optional and disables the Actions binding controls if missing.
The characteristic configures actions only; it does **not** expose external
event injection, stored gameplay sequences, or arbitrary HID commands.

## Native keyboard/button transition diagnostics (optional)

Read-only characteristic `f364140d-00b0-4240-ba50-05ca45bf8abc`
contains a 12-byte little-endian schema v1:
- 0: version (1), 1: active native HID bit.
- 2..5: input-source transition FIFO overflow count (u32).
- 6..9: USB-output transition FIFO overflow count (u32).
- 10: output transition queue depth (u8), 11: reserved.

The Windows Diagnostics page shows these counters, without exposing raw key
input or turning the BLE settings link into an input forwarding path. Queue
overflows explicitly prioritize release/recovery and are not a claim of fully
lossless delivery under unlimited backpressure.

## Independent native mouse-axis scaling (optional)

Firmware with native USB passthrough exposes `f3641413-00b0-4240-ba50-05ca45bf8abc`,
a 6-byte characteristic: version 1, selected profile index (0–2), horizontal
percentage LE16 and vertical percentage LE16. Both gains are validated from
25 to 400 inclusive; defaults are 100%. Writes require an encrypted BLE
connection, apply live in generic native HID, and persist when **Save to device**
is selected. XInput translation and raw single-interface HID proxy reports
are unaffected. Older firmware without this characteristic continues to work.

## USB completion telemetry

Characteristic `f3641414-00b0-4240-ba50-05ca45bf8abc` is a read-only
20-byte schema v1: version at byte 0, mounted/native mode flags byte 1,
reserved bytes 2–3, and LE32 values for total completed USB IN transfers
(bytes 4–7), failed USB IN transfers (8–11), last successful transfer
completion interval in microseconds (12–15), and maximum interval (16–19).

The counters are incremented on HID and XInput endpoint transfer-completion
callbacks. They are not report-enqueue counters, USB poll rates, synchronized
host-to-device latencies, or evidence that a Windows application processed
the reports. Counts cover multiple output interfaces and USB sessions.


## Expanded native action protocol

The original characteristic `f364140b` remains a v1 eight-byte packet
`[1, profile, enabled, 5 bindings]` for old clients. The preferred v2 characteristic
`f3641417` is 16 bytes: `[2, profile, enabled, 13 bindings]`, ordered as
Tap, Neo, Bunny, Superglide, Mantle, A/D bridge, W/S bridge, Yuki, RAF,
Turbo Loot, Spam Inspect, Finisher, Armour Swap. All bindings validate for
unique non-reserved HID usages; Mouse4 and Mouse5 are `0x80` and `0x81`.

Extra timing characteristic `f3641418` (v1, 18 bytes) contains profile
and eight LE16 timings: bridge, Yuki, RAF, loot cadence, inspect cadence,
finisher hold, armour stage, utility press. Writes require encrypted BLE.
The original 8-field action timing characteristic remains separate.

## Loader-style native HID input policy (optional, encrypted)

Characteristic UUID `f3641419-00b0-4240-ba50-05ca45bf8abc` adds an
independent, per-profile 11-byte packet (v1): `[1,profile,fps_lo,fps_hi,
jump_key,crouch_key,jump_press_ms,crouch_press_ms,strafe_chord,
strafe_directions,socd_policy]`. FPS=0 preserves manual timing; 60–360
uses a nominal one-frame delay; press durations 1–30 ms; directions 4 or 8;
SOCD 0 off, 1 neutral, 2 last-physical-input. Output usages support keyboard
and HID modifier codes (0xE0–0xE7). Firmware rejects invalid combinations,
including a jump press that is not shorter than the selected frame interval.
All writes are encrypted and changes apply live. Profile Save persists them
in NVS `action_load_1`, independently of legacy timing blobs.
