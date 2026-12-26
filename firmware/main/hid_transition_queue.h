#pragma once
/*
 * Fixed-capacity output transition FIFO for native HID.
 * Stores absolute logical states, not mouse deltas (which are accumulated).
 * If saturated, replace stale history with neutral -> latest so a host can
 * never be left holding a forgotten key due to queue overflow.
 */
#include "input_state.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HID_TRANSITION_QUEUE_CAPACITY 48

typedef struct {
    uint8_t modifiers;
    uint8_t keys[HID_KEYS_MAX];
    uint8_t mouse_buttons;
    uint16_t consumer_usage;
} hid_transition_t;

typedef struct {
    hid_transition_t entries[HID_TRANSITION_QUEUE_CAPACITY];
    uint8_t head;
    uint8_t count;
    uint8_t max_depth;
    uint32_t overflows;
} hid_transition_queue_t;

hid_transition_t hid_transition_from_input(const hid_input_state_t *state);
bool hid_transition_equal(const hid_transition_t *a, const hid_transition_t *b);
void hid_transition_queue_clear(hid_transition_queue_t *queue);
void hid_transition_queue_push(hid_transition_queue_t *queue, const hid_transition_t *value);
bool hid_transition_queue_peek(const hid_transition_queue_t *queue, hid_transition_t *out);
bool hid_transition_queue_pop(hid_transition_queue_t *queue, hid_transition_t *out);
