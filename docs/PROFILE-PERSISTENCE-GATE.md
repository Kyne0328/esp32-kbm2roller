# Profile persistence and release gate

This is a release-blocking verification checklist for the dual-ESP32-S3
`s3pad` configuration service. Never report a firmware profile as "persistent"
solely because a BLE write succeeded; that only proves a live setting changed.

## Evidence levels

| Level | Evidence | Current |
|---|---|---|
| Source | Versioned NVS schema and bounded BLE reads/writes | Present |
| Native CI | Host NVS simulator plus mocked desktop BLE state transitions | Tested in CI |
| Firmware CI | ESP-IDF build matrix and Windows config app build | Check current Actions run |
| Hardware | Real flash/NVS, power cycle, reconnect, raw HID input | **Not yet verified** |
| Gameplay | In-game results of movement actions | **Not verified** |

## Bench setup

1. Build/flash both boards from the **same pinned commit**, with appropriate
   flash layout and board roles; record commit, variant, app version, board revisions,
   flash commands, and USB hub model. Do not mix a newer desktop client with older
   firmware in an undocumented compatibility test.
2. Connect the Windows configuration app over encrypted BLE to the **pad**
   board; record the firmware, BLE protocol and profile schema versions.
3. Observe native input reports with a local HID/input viewer, not an online game.
   Confirm physical keyboards and mice still work with all action bindings disabled.

## Power-cycle persistence — MUST PASS

1. Choose profile **Raw**. Record its saved baseline.
2. Change mouse scaling, steering settings, a mapping, at least one native action
   key, one standard action timing, one **extra cadence** and independent
   native mouse X/Y scaling. Apply each over BLE and perform readback.
3. Select **Save to device**. Read back again, and record all values.
4. **Remove power from the pad**, restore it, reconnect the BLE app, and read
   the same profile fields. Repeat with a reboot of both ESP32 boards.
5. Repeat for the FPS and Precision profiles and active-profile selection.
6. **Pass:** every saved value survives both types of reboot; values not
   explicitly saved remain at the last persisted baseline.

## Cross-device and partial-read safety — MUST PASS

1. Connect pad A, change a setting but do not save, then select pad B.
   Confirm the app warns before discarding A's unsaved edits.
2. **Pass:** B's first load performs reads only and displays B's values.
   No write characteristic on B receives settings originating from A.
3. Force a BLE failure midway through reading profile B (for example,
   disconnect during the action-timing read).
4. **Pass:** the displayed profile and selected profile index remain the
   previous successfully loaded profile. Subsequent edits must not target B.
   If the connection is lost, the UI must prevent writes until reconnect.

## Selective reset — MUST PASS

1. Save distinctive settings for profiles A and B.
2. Make an additional **unsaved** live edit in A.
3. Select B, reset B to defaults, and reconnect without saving A.
4. **Pass (before reboot):** B is reset; A's live edit still appears live
   and is marked unsaved.
5. **Pass (after power cycle):** B remains at defaults; A returns to its
   previously saved values. Resetting B must not persist A's unsaved edit.
6. Exercise the same scenario for bindings, legacy timing, extra cadence,
   and native axis scaling.

## Failure and disconnect safety — MUST PASS

1. Simulate NVS storage failure on profile activation.
   **Pass:** return an error without changing the active profile.
2. Cause a failed profile reset (with an injectable NVS commit failure).
   **Pass:** the app reports the failure without showing success.
   Inspect NVS after power cycle for partial writes.
3. Hold a physical keyboard key and unplug the host peripheral.
   **Pass:** the pad emits a neutral/released state, without stuck input.
4. Repeat with mouse buttons and with the inter-chip UART interrupted.
5. Repeat interrupted BLE writes, reconnection and Windows sleep/resume.

## Release decision

- Do **not** publish a stable release solely on green GitHub Actions.
- CI's NVS simulator is not the real flash driver, nor proof of power-loss atomicity
  across multiple NVS keys. The physical reset and power-loss matrix above is
  mandatory before calling this a verified release.
- Pin a tested commit SHA. Once hardware evidence has passed, publish the
  release from **that exact SHA**, attach matching firmware role/variant
  artifacts and desktop build, and record SHA256 digests and test evidence.
- If publishing early for testers, label it **pre-release / hardware unverified**.
  Do not describe untested movement presets as successful in-game mechanics.
