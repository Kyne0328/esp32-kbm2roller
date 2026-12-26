# Native movement-action profiles

The USB **keyboard/mouse passthrough** identity includes a deterministic,
physical-input-preserving action engine on the **s3pad**. It does not operate
in Cyclone 2/XInput mode: Apex-style keyboard lurch inputs cannot be recreated
merely by changing an analog stick. Switch to native HID with **Ctrl+Alt+G**.

Build the `s3pad` firmware with `CONFIG_APP_NATIVE_MOVEMENT_ACTIONS=y`
(the checked-in s3pad variant enables it). Reflash that chip; the input-side
firmware does not need a new protocol because the held-key state is already
forwarded. The action hotkeys are consumed in native mode.

| Physical activation | Action | Firmware behavior |
|---|---|---|
| Hold A or D and the bound Tap Strafe key (F6 by default) | Tap Strafe | Repeated W make/break pulses for up to 240 ms **only while A or D is physically held**; turn the mouse yourself. A physically held W takes precedence. |
| Hold F7 | Neo Strafe | Cycles eight directional keyboard phases W / WD / D / DS / S / SA / A / AW. Pauses the synthetic direction if physical WASD is held. Does not rotate camera. |
| Hold F8 | Bunny Hop | Pulses Space while held; repeated physical jump input remains owned by the user. No ground-contact sensor exists. |
| Tap F9 | Superglide | One-shot jump followed by Left Ctrl after a configured delay; activate manually near the end of a mantle. |
| Tap F10 | Mantle Jump | One-shot backward cancel, interact E, and two separate jump pulses. Start manually at the appropriate mantle/zipline point. |

**Escape aborts** an action. Multiple simultaneous action hotkeys produce no
synthetic output. Removing the keyboard or losing the inter-chip link clears
all generated state. Switching back to XInput resets the action engine. The
engine only edits the local outgoing report copy: physical held keys and mouse
movement retain ownership and are never overwritten to fake a release.
Existing Ctrl+Alt+G mode switching and Ctrl+Alt+P profiles remain unchanged.

### Build-time timing controls

Run `idf.py menuconfig` for the pad variant and open **HID bridge ->
Native movement-action profiles**. Tap pulse/duration, Neo phase time,
Bunny period/press duration, Superglide stagger/hold and Mantle second-jump
gap are adjustable. The starter values are deterministic and are **not**
verified to work with any particular title, frame rate or input configuration.
The engine has no access to in-game position, state, wall contact or physics.
These are user-activated HID key sequences, not guaranteed game actions.

The BLE configuration application supports live per-profile action keybindings and
the master enable switch. Action pulse timings have per-profile live BLE controls in current firmware; build-time options remain defaults.
Do not confuse Input Lab trajectory previews with device-level movement output.

Host-side regression test: `bash scripts/test-native.sh`.
Run a firmware build and real hardware/Windows tests before relying on it.

## One-button controls in the Windows app

Open **Actions** in the configuration app. Click a binding and press one key
(or select a convenient key such as C, V, or a mouse side button from the picker).
One binding means **one configurable trigger**, not that every movement action
needs no movement input. Tap Strafe still requires you to hold physical A or D
while triggering it. The activation key is consumed only while native-HID actions
are enabled. Each of the Raw, FPS, and Precision profiles has its own action binds.
Assignments apply over an encrypted BLE link immediately and are persisted by
**Save to device**. Escape cancels key capture; Backspace unbinds an action.
Duplicate bindings, movement keys W/A/S/D, Space, and Escape are rejected.

Older firmware has no Actions characteristic: the UI will indicate that an
update is required rather than pretending edits were saved. Default keys remain
F6 through F10. The action engine does not run in the XInput output identity.
