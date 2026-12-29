# KBM XInput Control

Windows desktop configurator for the `s3pad` firmware. The wired Cyclone 2 XInput profile remains connected over USB while this app uses Bluetooth LE only for settings and low-rate telemetry.

## What it controls

- Raw / FPS / Precision profile selection
- WASD smoothing, attack, release and walk magnitude
- Mouse sensitivity divisor and EMA smoothing
- Radial right-stick response curve
- ADS sensitivity and blend time
- Mouse 1-5 and keyboard button mappings
- Independent native HID mouse X/Y scaling (25–400%) via the Native HID screen
- Per-profile native movement and utility action triggers (13 supported actions,
  including Tap Strafe, Neo Strafe, Bunny Hop, Superglide, Mantle Jump and
  directional bridges), master switch and one-click reset. Action triggers
  are configurable keyboard buttons or Mouse 4/5; Neo Strafe also supports a
  configurable LCtrl+Space chord.
- Wheel up/down mappings and pulse duration
- Live left/right stick and mouse telemetry
- Save to NVS and reset-to-firmware-default actions

Slider changes are sent to the ESP32 after a short debounce and take effect immediately.
Action keybinds use the optional native-actions BLE characteristic. In controller mode,
the physical USB keyboard is not directly visible to Windows, so the Actions page also
provides a keyboard-key picker and dedicated Mouse 4/5 choices for rebinding.
Changes remain RAM-only until **Save to device** is pressed.

## Build

The frontend is plain HTML/CSS/JavaScript served directly by Tauri. There is no Node runtime,
package manager or frontend dependency tree.

Requirements on Windows:

- Rust stable toolchain with the MSVC target
- Visual Studio Build Tools / Windows SDK required by Tauri
- Microsoft WebView2 Runtime (normally present on Windows 10/11)
- Bluetooth LE adapter

Build:

```powershell
cd config-app/src-tauri
cargo build --release
```

The executable is written to:

```text
config-app/src-tauri/target/release/kbm-xinput-control.exe
```

For an NSIS bundle, install the Tauri CLI and run `tauri build` from `config-app/src-tauri`.

## First use

1. Flash the new `s3pad` firmware with `CONFIG_APP_BLE_CONFIG=y`.
2. Keep Board B connected to the PC by USB as usual. Windows still sees the Cyclone 2 XInput controller.
3. Start **KBM XInput Control**.
4. The app scans for the custom service and automatically connects when exactly one bridge is found.
5. Move sliders or mappings. Changes apply live.
6. Press **Save to device** to persist all three profiles in NVS.

No CP2102 is required for normal configuration. UART remains useful for firmware logs and
debugging only.

## BLE protocol

See [../docs/BLE-CONFIG.md](../docs/BLE-CONFIG.md). The protocol deliberately keeps every writable
payload at 20 bytes or less so it does not depend on a negotiated large MTU.

## Device replay and advanced native HID

In Diagnostics, **On-device diagnostic replay** supports single-pass,
bounded physical keyboard/mouse capture and replay with encrypted BLE session
and local GPIO confirmation. It has independent firmware state, not a profile
macro, and never uploads arbitrary input events. The Native HID screen exposes
two-interface HID proxy availability where matching optional two-wire firmware
is flashed on both ESP32-S3 devices. Standard Feature/Output class GET_REPORT
forwards to the real physical interface with a bounded 180-ms timeout;
arbitrary vendor USB configurations remain unsupported.

## Physical peripheral identity

The Native HID page has a separate encrypted BLE toggle for adopting the
VID/PID and USB string names of the physically connected and eligible HID
device, only while raw HID proxy mode is used. The identity is not arbitrary
or user-editable, and is not persisted across reboot. Generic passthrough and
Cyclone 2 modes are unaffected. This increases the likelihood that manufacturer
software using standard HID reports can discover the device; it does not
reproduce non-HID endpoints or proprietary USB control paths.
