#pragma once

/* Shared, version-independent profile schema for native HID input behavior.
 * No ESP-IDF dependency: the sequencer and NVS/host tests validate identically. */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t fps_target;       /* 0 = legacy manual stagger; 60..360 = one frame */
    uint8_t jump_key;         /* HID key or modifier usage (0xe0..0xe7) */
    uint8_t crouch_key;
    uint8_t jump_press_ms;    /* Report-scale pulse, never sub-USB-frame */
    uint8_t crouch_press_ms;
    uint8_t strafe_chord;     /* 1 = LCtrl + Space, hold both; 0 = action key */
    uint8_t strafe_directions;/* physical-steered: 4 cardinal or 8 incl diagonals */
    uint8_t socd_policy;      /* 0 = passthrough, 1 = neutral, 2 = last input */
} native_action_loader_t;

static inline bool native_action_output_key_valid(uint8_t key)
{
    return (key >= 0x04 && key <= 0x52 && key != 0x29) ||
           (key >= 0xe0 && key <= 0xe7);
}
static inline bool native_action_loader_valid(const native_action_loader_t *v)
{
    if (!v || (v->fps_target && (v->fps_target < 60 || v->fps_target > 360)) ||
        !native_action_output_key_valid(v->jump_key) ||
        !native_action_output_key_valid(v->crouch_key) ||
        v->jump_press_ms < 1 || v->jump_press_ms > 30 ||
        v->crouch_press_ms < 1 || v->crouch_press_ms > 30 ||
        v->strafe_chord > 1 ||
        (v->strafe_directions != 4 && v->strafe_directions != 8) ||
        v->socd_policy > 2) return false;

    /* The press and the next-frame crouch must be distinct report edges.
     * A 1 ms USB report cadence cannot guarantee sub-millisecond pulses. */
    return !v->fps_target || (uint32_t)v->jump_press_ms * v->fps_target < 1000;
}
