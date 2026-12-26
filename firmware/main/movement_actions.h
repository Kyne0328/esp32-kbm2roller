#pragma once
/* Physical-key-owned movement sequences for native USB HID mode only.
 * This module never changes the source accumulator or XInput reports. */
#include <stdint.h>
#include "input_state.h"

typedef enum {
    MOVEMENT_ACTION_NONE = 0,
    MOVEMENT_ACTION_TAP_STRAFE = 1,
    MOVEMENT_ACTION_NEO_STRAFE = 2,
    MOVEMENT_ACTION_BUNNY_HOP = 3,
    MOVEMENT_ACTION_SUPERGLIDE = 4,
    MOVEMENT_ACTION_MANTLE_JUMP = 5
} movement_action_kind_t;

typedef struct {
    uint16_t tap_pulse_ms;
    uint16_t tap_duration_ms;
    uint16_t neo_step_ms;
    uint16_t bunny_period_ms;
    uint16_t bunny_down_ms;
    uint16_t super_stagger_ms;
    uint16_t super_hold_ms;
    uint16_t mantle_jump_gap_ms;
} movement_actions_config_t;

typedef struct {
    movement_actions_config_t config;
    /* Each action has a single, remappable HID key or mouse-side-button trigger.
     * 0 disables an action; 0x80=Mouse 4, 0x81=Mouse 5. */
    uint8_t bindings[5];
    bool enabled;
    movement_action_kind_t active;
    int64_t started_us;
    uint8_t previous_mask;
    uint32_t activations[5];
} movement_actions_t;

void movement_actions_init(movement_actions_t *engine);
void movement_actions_reset(movement_actions_t *engine);
void movement_actions_set_bindings(movement_actions_t *engine, bool enabled,
                                   const uint8_t bindings[5]);
void movement_actions_set_config(movement_actions_t *engine,
                                 const movement_actions_config_t *config);
/* out is an owned copy from input_state_take; never modify the physical source state.
 * Defaults: F6=Tap, F7=Neo, F8=Bunny, F9=Superglide, F10=Mantle.
 * The Tap Strafe binding arms a pulse sequence; A or D must be physically held
 * for a W pulse to be appended. Trigger and directional input are distinct.
 * Bindings are per-profile and can be edited over BLE. Escape cancels. */
void movement_actions_step(movement_actions_t *engine, hid_input_state_t *out,
                           int64_t now_us);
