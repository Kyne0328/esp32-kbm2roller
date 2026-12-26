#include "hid_transition_queue.h"
#include <string.h>

hid_transition_t hid_transition_from_input(const hid_input_state_t *state)
{
    hid_transition_t out = {0};
    if (!state) return out;
    if (state->keyboard_connected) {
        out.modifiers = state->modifiers;
        memcpy(out.keys, state->keys, sizeof(out.keys));
        out.consumer_usage = state->consumer_usage;
    }
    if (state->mouse_connected) out.mouse_buttons = state->mouse_buttons;
    return out;
}

bool hid_transition_equal(const hid_transition_t *a, const hid_transition_t *b)
{
    return a && b &&
           a->modifiers == b->modifiers &&
           memcmp(a->keys, b->keys, sizeof(a->keys)) == 0 &&
           a->mouse_buttons == b->mouse_buttons &&
           a->consumer_usage == b->consumer_usage;
}

void hid_transition_queue_clear(hid_transition_queue_t *queue)
{
    if (!queue) return;
    queue->head = 0;
    queue->count = 0;
}

static void push_raw(hid_transition_queue_t *queue, const hid_transition_t *value)
{
    const unsigned tail = ((unsigned)queue->head + queue->count) %
                          HID_TRANSITION_QUEUE_CAPACITY;
    queue->entries[tail] = *value;
    queue->count++;
    if (queue->count > queue->max_depth) queue->max_depth = queue->count;
}

void hid_transition_queue_push(hid_transition_queue_t *queue, const hid_transition_t *value)
{
    if (!queue || !value) return;
    if (queue->count) {
        const unsigned tail = ((unsigned)queue->head + queue->count - 1) %
                              HID_TRANSITION_QUEUE_CAPACITY;
        if (hid_transition_equal(&queue->entries[tail], value)) return;
    }
    if (queue->count == HID_TRANSITION_QUEUE_CAPACITY) {
        /* Explicitly recover from an overload, never silently skip a release.
         * A neutral report must reach the PC before the latest held state. */
        queue->overflows++;
        hid_transition_queue_clear(queue);
        const hid_transition_t neutral = {0};
        push_raw(queue, &neutral);
        if (hid_transition_equal(&neutral, value)) return;
    }
    push_raw(queue, value);
}

bool hid_transition_queue_peek(const hid_transition_queue_t *queue,
                               hid_transition_t *out)
{
    if (!queue || !out || !queue->count) return false;
    *out = queue->entries[queue->head];
    return true;
}

bool hid_transition_queue_pop(hid_transition_queue_t *queue, hid_transition_t *out)
{
    if (!hid_transition_queue_peek(queue, out)) return false;
    queue->head = (uint8_t)((queue->head + 1) % HID_TRANSITION_QUEUE_CAPACITY);
    --queue->count;
    return true;
}
