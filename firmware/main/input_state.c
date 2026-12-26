/* Shared input accumulator - see input_state.h. */

#include "input_state.h"
#include "input_accumulator.h"
#include "hid_transition_queue.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "input";

static hid_input_state_t s_state;
/* The receiver records every changed absolute input state before the mapper
 * samples it, including press+release arriving within one 1ms mapper tick.
 * Motion deltas remain in the existing saturating accumulator. */
static hid_transition_queue_t s_input_edges;
static bool s_capture_transitions;

static void record_edge_locked(void)
{
    if (!s_capture_transitions) return;
    const hid_transition_t next = hid_transition_from_input(&s_state);
    hid_transition_queue_push(&s_input_edges, &next);
}

/*
 * A spinlock rather than a mutex, matching ble_hid_host.c: the producers run in driver
 * callbacks and the consumer is a 100 Hz task, so the critical sections are a handful of
 * assignments and must not block.
 */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void input_state_take(hid_input_state_t *out)
{
    taskENTER_CRITICAL(&s_mux);
    *out = s_state;
    s_state.mouse_dx = 0;
    s_state.mouse_dy = 0;
    s_state.mouse_wheel = 0;
    taskEXIT_CRITICAL(&s_mux);
}

void input_state_snapshot(hid_input_state_t *out)
{
    taskENTER_CRITICAL(&s_mux);
    *out = s_state;
    taskEXIT_CRITICAL(&s_mux);
}

void input_state_set_keyboard(uint8_t modifiers, const uint8_t keys[HID_KEYS_MAX])
{
    taskENTER_CRITICAL(&s_mux);
    const bool changed = !s_state.keyboard_connected ||
                         modifiers != s_state.modifiers ||
                         memcmp(s_state.keys, keys, HID_KEYS_MAX) != 0;
    s_state.keyboard_connected = true;
    s_state.modifiers = modifiers;
    memcpy(s_state.keys, keys, HID_KEYS_MAX);
    if (changed) record_edge_locked();
    taskEXIT_CRITICAL(&s_mux);
}

void input_state_set_consumer(uint16_t usage)
{
    taskENTER_CRITICAL(&s_mux);
    if (s_state.consumer_usage != usage) {
        s_state.consumer_usage = usage;
        record_edge_locked();
    }
    taskEXIT_CRITICAL(&s_mux);
}

void input_state_accum_mouse(uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel)
{
    taskENTER_CRITICAL(&s_mux);
    const bool buttons_changed = !s_state.mouse_connected ||
                                 s_state.mouse_buttons != buttons;
    s_state.mouse_connected = true;
    s_state.mouse_buttons = buttons;
    if (buttons_changed) record_edge_locked();
    s_state.mouse_dx = input_accum_saturating_add(s_state.mouse_dx, dx);
    s_state.mouse_dy = input_accum_saturating_add(s_state.mouse_dy, dy);
    s_state.mouse_wheel = input_accum_saturating_add(s_state.mouse_wheel, wheel);
    taskEXIT_CRITICAL(&s_mux);
}

void input_state_set_keyboard_present(bool present)
{
    uint8_t was_mods;
    uint8_t was_key;

    taskENTER_CRITICAL(&s_mux);
    s_state.keyboard_connected = present;
    was_mods = s_state.modifiers;
    was_key = s_state.keys[0];
    if (!present) {
        s_state.modifiers = 0;
        memset(s_state.keys, 0, sizeof(s_state.keys));
        s_state.consumer_usage = 0;
    }
    if (!present && (was_mods || was_key)) record_edge_locked();
    taskEXIT_CRITICAL(&s_mux);

    /* Logged outside the critical section, and only when something was actually held, so the
     * log carries the proof that this path releases stuck keys. */
    if (!present && (was_mods || was_key)) {
        ESP_LOGW(TAG, "keyboard gone - released keys still held: mod=0x%02x key=0x%02x",
                 was_mods, was_key);
    }
}

void input_state_set_mouse_present(bool present)
{
    uint8_t was_held;

    taskENTER_CRITICAL(&s_mux);
    s_state.mouse_connected = present;
    was_held = s_state.mouse_buttons;
    if (!present) {
        s_state.mouse_buttons = 0;
        s_state.mouse_dx = 0;
        s_state.mouse_dy = 0;
        s_state.mouse_wheel = 0;
    }
    if (!present && was_held) record_edge_locked();
    taskEXIT_CRITICAL(&s_mux);

    if (!present && was_held) {
        ESP_LOGW(TAG, "mouse gone - released buttons still held: 0x%02x", was_held);
    }
}

/* Input-side event FIFO is separate from the most-recent-state XInput view. */
bool input_state_take_transition(hid_input_state_t *out)
{
    if (!out) return false;
    taskENTER_CRITICAL(&s_mux);
    hid_transition_t edge;
    const bool valid = hid_transition_queue_pop(&s_input_edges, &edge);
    if (valid) {
        memset(out, 0, sizeof(*out));
        out->keyboard_connected = true;
        out->mouse_connected = true;
        out->modifiers = edge.modifiers;
        memcpy(out->keys, edge.keys, HID_KEYS_MAX);
        out->mouse_buttons = edge.mouse_buttons;
        out->consumer_usage = edge.consumer_usage;
    }
    taskEXIT_CRITICAL(&s_mux);
    return valid;
}

bool input_state_transitions_pending(void)
{
    taskENTER_CRITICAL(&s_mux);
    const bool pending = s_input_edges.count != 0;
    taskEXIT_CRITICAL(&s_mux);
    return pending;
}

void input_state_transitions_clear(void)
{
    taskENTER_CRITICAL(&s_mux);
    hid_transition_queue_clear(&s_input_edges);
    taskEXIT_CRITICAL(&s_mux);
}

void input_state_set_transition_capture(bool enabled)
{
    taskENTER_CRITICAL(&s_mux);
    if (s_capture_transitions != enabled) {
        /* Keep the XInput path free of stale native-only queued transitions. */
        hid_transition_queue_clear(&s_input_edges);
        s_capture_transitions = enabled;
    }
    taskEXIT_CRITICAL(&s_mux);
}

uint32_t input_state_transition_overflows(void)
{
    taskENTER_CRITICAL(&s_mux);
    const uint32_t count = s_input_edges.overflows;
    taskEXIT_CRITICAL(&s_mux);
    return count;
}
