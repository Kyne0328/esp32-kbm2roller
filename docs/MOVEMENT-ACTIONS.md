# Native HID actions: movement and utilities

This firmware subsystem is **not** part of the Cyclone 2 XInput translator.
Select generic native keyboard/mouse mode with Ctrl+Alt+G. The raw HID proxy
does not modify physical reports with action macros.

## Convenient default bindings (new profiles / reset)

| Action | Default trigger | Behavior |
|---|---|---|
| Tap Strafe | Mouse5 + physical A/D | Forward pulses while A or D remains physically held |
| Strafer (Neo) | **LCtrl + Space** (hold; configurable) | Physical WASD selects four-way or eight-way movement; opposing directions retain the last selected direction without stopping. Mouse4 works when chord mode is disabled. |
| Bunny Hop | Z (hold) | Space pulses |
| Superglide | **C** (tap) | Separate jump and crouch pulses. Default 140 FPS target, output Space then LCtrl; optionally change crouch output to C. |
| Mantle Jump | X (tap) | Manual mantle-cancel + interact + jumps |
| A ↔ D Bridge | Q (tap) | Five-stage left/right transition; alternates direction |
| W ↔ S Bridge | T (tap) | Five-stage forward/back transition; alternates direction |
| Yuki preset | V (tap) | Three-phase fixed airborne input preset |
| RAF preset | B (hold) | Forward-diagonal alternation with jump pulses |
| Turbo Loot | E (hold) | Repeated interact attempts at configured cadence |
| Spam Inspect | N (hold) | Repeated inspect inputs |
| Finisher | F (tap) | Contextual interact hold of configured duration |
| Armour Swap | G (tap) | Menu interact followed by click at current mouse position |

All 13 ordinary triggers can be rebound or disabled through **Actions** in the Windows app.
Neo's configured trigger is ignored while its LCtrl + Space chord mode is enabled.
Reserved physical keys W/A/S/D, Space and Escape cannot be triggers. Escape
cancels. Multiple simultaneous triggers fail closed. Physical source input
takes priority in all macros. Modes and link loss reset the sequencer.

**Implementation model (loader-style input, not proprietary algorithm copying)**

- The firmware executes in the **generic native-HID mode** only. It never installs
  a keyboard hook or calls Windows `SendInput`; those APIs were observed in a
  desktop loader, whereas ESP32-KK emits standard HID reports.
- The Strafer is **user-steered**: your physical W/A/S/D controls output, not a
  predefined circular sequence. Eight-way mode includes diagonals (W+A, W+D,
  S+A, S+D); four-way chooses the most recently selected cardinal axis.
  Hold **Left Ctrl + Space** to activate and release either to stop on the next
  input sample. Both chord keys pass through as physical input, including
  Space for jumping. Alternatively, set activation to the rebindable Neo
  action key (Mouse4 by default).
- If **A+D** overlap while strafing, the last unambiguous A or D continues;
  if **W+S** overlap, the last unambiguous W or S continues. The axis is not
  disabled, no automatic reversal is selected, and the press cadence is not
  restarted by a conflicting key. When an opposing pair is first pressed
  simultaneously without any history, that axis stays neutral rather than
  fabricating a direction. Releasing one key selects the remaining key at
  once. Both axis latches are cleared on activation end or sequencer reset.
  Releasing every directional key yields neutral output while the chord is held.
- The existing per-profile **Neo step** setting now means **press cadence**,
  not phase duration: each user-selected direction creates a repeating key
  press with a short release of 2–8 ms (bounded one-eighth of the interval).
  This produces distinct HID key-down edges, and switching directions starts
  the new direction immediately. The brief release is intentional and does
  not terminate the Strafer; actual in-game momentum is not measured or
  guaranteed.
- Each generated movement press replaces the WASD keys **only in a copy of the
  outbound report**. Nonmovement physical keys are preserved. Cancellation,
  disconnect, and mode change return to the unmodified physical state. When a
  synthetic report cannot fit in a six-key boot report, it leaves the original
  state intact instead of dropping physical keys.
- SOCD handling is a separate, optional per-profile physical input policy:
  Off, Neutral (both opposing keys dropped), or Last pressed (A/D and W/S
  independently; a truly simultaneous tie is neutral). A release restores
  the other physically held key. No synthesized keys participate in SOCD
  priority bookkeeping.
- The FPS-target Superglide mode produces separate jump and crouch pulses,
  with the second beginning after the jump release plus a nominal
  `1,000,000 / target_fps` µs. The
  pulse durations and output key codes are configurable independently of the
  activation key. The default uses **C as the action trigger** and **Left Ctrl
  as the crouch output**, avoiding an accidental implicit change of the user's
  requested trigger. Select C as crouch output if the game expects C; the
  action-trigger's physical C is consumed, and synthetic C is emitted only
  in the configured crouch phase. Manual mode (FPS=0) preserves the previous
  stagger/hold timing path for saved/legacy behavior.
- The **1 ms pad mapper tick**, TinyUSB report queue and host USB polling put
  a practical lower bound on observable press/release duration. The observed
  desktop loader's submillisecond synthetic keypresses are *not* reproduced
  as submillisecond HID pulses; 1–30 ms pulses are supported but 2 ms or
  longer is recommended for reliable report edges. A FPS target is not an
  automatic measurement of game FPS or real game-frame synchronization.

**Important limits:** The Yuki and RAF presets are explicit deterministic
starting patterns, not authoritative reconstructions of competitive techniques.
The bridge cannot inspect game coordinates, recognize a Shield Core, or detect
ground contact, loot inventory, downed enemies or animation windows.
Armour Swap and Finisher remain context-dependent manual aids. Turbo Loot
repeats interact on the item the player points at and does not select loot.

All timings and the independent native input policy are configurable per profile over BLE and persisted on Save.
The original timing characteristic remains unchanged; eight additional
timings use a separate characteristic. The legacy 5-action characteristic
is retained, while the v2 13-action characteristic is preferred by the new
Windows app. NVS action storage migrates customized old keys and upgrades
unchanged F6-F10 defaults to nearby keys. If a migrated custom binding
conflicts with a new default, the new action is left unbound.

The native policy characteristic is `f3641419-00b0-4240-ba50-05ca45bf8abc`,
with eleven bytes: version (1), profile index, LE16 FPS (0 or 60–360), jump
usage, crouch usage (HID modifiers use 0xE0–0xE7), jump pulse ms, crouch pulse
ms, chord-enable, steering direction mode (4/8), SOCD policy (0/1/2).
The wire format and NVS layout are unchanged; existing profiles automatically
use user-steered behavior after flashing this firmware. The separate SOCD
policy remains applicable to ordinary movement outside the active Strafer. NVS uses the
independent versioned `action_load_1` key so existing profiles migrate
without modifying their original schema. New clients read the optional
characteristic and disable the controls when connected to old firmware.

No action is guaranteed to perform a game mechanic without physical validation.
These are deterministic HID input sequences. Respect the game/server rules for
automated gameplay input.
