#include <assert.h>
#include <stdio.h>
#include "../firmware/main/input_trace.h"
int main(void)
{
    input_trace_ring_t ring = {0};
    input_trace_event_t event;
    const uint8_t a[2] = {4,0};
    input_trace_add(&ring, 1, 1, 1, a, 2);
    assert(ring.next_sequence == 0);
    input_trace_enable(&ring, true);
    input_trace_add(&ring, 1, 1, 100, a, 2);
    assert(input_trace_read(&ring, 0, &event));
    assert(event.stage == 1 && event.kind == 1 &&
           event.timestamp_us == 100 && event.payload[0] == 4);
    input_trace_add(&ring, 2, 2, 101, a, 0);
    assert(ring.next_sequence == 1);
    for (unsigned i = 1; i <= INPUT_TRACE_CAPACITY; ++i)
        input_trace_add(&ring, 2, 2, i + 100, a, 2);
    assert(ring.overwritten == 1);
    assert(input_trace_oldest(&ring) == 1);
    assert(!input_trace_read(&ring, 0, &event));
    assert(input_trace_read(&ring, INPUT_TRACE_CAPACITY, &event));
    assert(event.timestamp_us == 100 + INPUT_TRACE_CAPACITY);
    input_trace_reset(&ring);
    assert(ring.next_sequence == 0 && !ring.enabled && ring.overwritten == 0);
    puts("input trace ring tests passed");
    return 0;
}
