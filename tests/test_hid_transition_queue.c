#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/hid_transition_queue.h"

static hid_transition_t press(uint8_t key)
{
    hid_transition_t state = {0};
    state.keys[0] = key;
    return state;
}
int main(void)
{
    hid_transition_queue_t q = {0};
    const hid_transition_t neutral = {0};
    const hid_transition_t a = press(4);
    const hid_transition_t b = press(5);
    hid_transition_t out;
    hid_transition_queue_push(&q, &a);
    hid_transition_queue_push(&q, &a);
    hid_transition_queue_push(&q, &neutral);
    hid_transition_queue_push(&q, &b);
    assert(q.count == 3 && q.max_depth == 3);
    assert(hid_transition_queue_pop(&q, &out) && hid_transition_equal(&out, &a));
    assert(hid_transition_queue_pop(&q, &out) && hid_transition_equal(&out, &neutral));
    assert(hid_transition_queue_pop(&q, &out) && hid_transition_equal(&out, &b));
    assert(!hid_transition_queue_pop(&q, &out));
    assert(q.count == 0);

    hid_input_state_t input = {.keyboard_connected = false, .mouse_connected = false,
                               .modifiers = 2, .keys = {4},
                               .mouse_buttons = 1, .consumer_usage = 0xE9};
    out = hid_transition_from_input(&input);
    assert(hid_transition_equal(&out, &neutral));
    input.keyboard_connected = input.mouse_connected = true;
    out = hid_transition_from_input(&input);
    assert(out.keys[0] == 4 && out.modifiers == 2 &&
           out.mouse_buttons == 1 && out.consumer_usage == 0xE9);

    hid_transition_queue_clear(&q);
    for (unsigned i = 0; i < HID_TRANSITION_QUEUE_CAPACITY; ++i) {
        hid_transition_t state = press((uint8_t)(i + 4));
        hid_transition_queue_push(&q, &state);
    }
    assert(q.count == HID_TRANSITION_QUEUE_CAPACITY);
    hid_transition_queue_push(&q, &b);
    assert(q.overflows == 1 && q.count == 2);
    assert(hid_transition_queue_pop(&q, &out) && hid_transition_equal(&out, &neutral));
    assert(hid_transition_queue_pop(&q, &out) && hid_transition_equal(&out, &b));
    assert(!hid_transition_queue_pop(&q, &out));
    printf("native HID transition queue tests passed\n");
    return 0;
}
