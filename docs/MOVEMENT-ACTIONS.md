# Native HID actions: movement and utilities

This firmware subsystem is **not** part of the Cyclone 2 XInput translator.
Select generic native keyboard/mouse mode with Ctrl+Alt+G. The raw HID proxy
does not modify physical reports with action macros.

## Convenient default bindings (new profiles / reset)

| Action | Default trigger | Behavior |
|---|---|---|
| Tap Strafe | Mouse5 + physical A/D | Forward pulses while A or D remains physically held |
| Neo Strafe | Mouse4 (hold) | Fixed eight-direction keyboard loop |
| Bunny Hop | Z (hold) | Space pulses |
| Superglide | **C** (tap) | Jump and then crouch after stagger |
| Mantle Jump | X (tap) | Manual mantle-cancel + interact + jumps |
| A ↔ D Bridge | Q (tap) | Five-stage left/right transition; alternates direction |
| W ↔ S Bridge | T (tap) | Five-stage forward/back transition; alternates direction |
| Yuki preset | V (tap) | Three-phase fixed airborne input preset |
| RAF preset | B (hold) | Forward-diagonal alternation with jump pulses |
| Turbo Loot | E (hold) | Repeated interact attempts at configured cadence |
| Spam Inspect | N (hold) | Repeated inspect inputs |
| Finisher | F (tap) | Contextual interact hold of configured duration |
| Armour Swap | G (tap) | Menu interact followed by click at current mouse position |

All 13 triggers can be rebound or disabled through **Actions** in the Windows app.
Reserved physical keys W/A/S/D, Space and Escape cannot be triggers. Escape
cancels. Multiple simultaneous triggers fail closed. Physical source input
takes priority in all macros. Modes and link loss reset the sequencer.

**Important limits:** The Yuki and RAF presets are explicit deterministic
starting patterns, not authoritative reconstructions of competitive techniques.
The bridge cannot inspect game coordinates, recognize a Shield Core, or detect
ground contact, loot inventory, downed enemies or animation windows.
Armour Swap and Finisher remain context-dependent manual aids. Turbo Loot
repeats interact on the item the player points at and does not select loot.

All timings are configurable per profile over BLE and persisted on Save.
The original timing characteristic remains unchanged; eight additional
timings use a separate characteristic. The legacy 5-action characteristic
is retained, while the v2 13-action characteristic is preferred by the new
Windows app. NVS action storage migrates customized old keys and upgrades
unchanged F6-F10 defaults to nearby keys. If a migrated custom binding
conflicts with a new default, the new action is left unbound.

No action is guaranteed to perform a game mechanic without physical validation.
These are deterministic HID input sequences. Respect the game/server rules for
automated gameplay input.
