#pragma once
/* Native HID action sequencer. Edits an outgoing copy only; never the physical source. */
#include <stdbool.h>
#include <stdint.h>
#include "input_state.h"
#include "native_action_loader.h"

#define MOVEMENT_ACTION_COUNT 13u

typedef enum {
    MOVEMENT_ACTION_NONE = 0,
    MOVEMENT_ACTION_TAP_STRAFE = 1,
    MOVEMENT_ACTION_NEO_STRAFE = 2,
    MOVEMENT_ACTION_BUNNY_HOP = 3,
    MOVEMENT_ACTION_SUPERGLIDE = 4,
    MOVEMENT_ACTION_MANTLE_JUMP = 5,
    MOVEMENT_ACTION_BRIDGE_AD = 6,
    MOVEMENT_ACTION_BRIDGE_WS = 7,
    MOVEMENT_ACTION_YUKI = 8,
    MOVEMENT_ACTION_RAF = 9,
    MOVEMENT_ACTION_TURBO_LOOT = 10,
    MOVEMENT_ACTION_SPAM_INSPECT = 11,
    MOVEMENT_ACTION_FINISHER = 12,
    MOVEMENT_ACTION_ARMOUR_SWAP = 13
} movement_action_kind_t;

typedef struct {
    /* Keep the existing eight timing fields first for source/profile compatibility. */
    uint16_t tap_pulse_ms;
    uint16_t tap_duration_ms;
    uint16_t neo_step_ms;
    uint16_t bunny_period_ms;
    uint16_t bunny_down_ms;
    uint16_t super_stagger_ms;
    uint16_t super_hold_ms;
    uint16_t mantle_jump_gap_ms;
    uint16_t bridge_step_ms;
    uint16_t yuki_step_ms;
    uint16_t raf_step_ms;
    uint16_t loot_cadence_ms;
    uint16_t inspect_cadence_ms;
    uint16_t finisher_hold_ms;
    uint16_t armour_step_ms;
    uint16_t utility_press_ms;
} movement_actions_config_t;

typedef struct {
    movement_actions_config_t config;
    native_action_loader_t loader;
    /* 0=off, 0x80=Mouse4, 0x81=Mouse5. All other values are HID usage codes. */
    uint8_t bindings[MOVEMENT_ACTION_COUNT];
    bool enabled;
    movement_action_kind_t active;
    int64_t started_us;
    uint16_t previous_mask;
    uint8_t physical_wasd_mask;
    uint8_t last_horizontal;  /* HID A/D key selected by most recent physical press. */
    uint8_t last_vertical;    /* HID W/S key selected by most recent physical press. */
    /* User-steered output latches: opposing pairs keep the last RESOLVED key,
     * separate from the independent physical SOCD policy. */
    uint8_t strafe_horizontal;
    uint8_t strafe_vertical;
    uint8_t strafe_last_axis;      /* 1 = horizontal; 2 = vertical */
    uint8_t strafe_output_mask;    /* Selected W/A/S/D bitmask, not last USB pulse */
    int64_t strafe_pulse_started_us;
    uint32_t activations[MOVEMENT_ACTION_COUNT];
} movement_actions_t;

void movement_actions_init(movement_actions_t *engine);
void movement_actions_reset(movement_actions_t *engine);
void movement_actions_set_bindings(movement_actions_t *engine, bool enabled,
                                   const uint8_t bindings[MOVEMENT_ACTION_COUNT]);
void movement_actions_set_config(movement_actions_t *engine,
                                 const movement_actions_config_t *config);
void movement_actions_set_loader(movement_actions_t *engine,
                                 const native_action_loader_t *loader);
void movement_actions_step(movement_actions_t *engine, hid_input_state_t *out,
                           int64_t now_us);
