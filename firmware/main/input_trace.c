#include "input_trace.h"
#include <string.h>

void input_trace_reset(input_trace_ring_t *ring)
{
    if (!ring) return;
    memset(ring, 0, sizeof(*ring));
}
void input_trace_enable(input_trace_ring_t *ring, bool enabled)
{
    if (ring) ring->enabled = enabled;
}
uint32_t input_trace_oldest(const input_trace_ring_t *ring)
{
    if (!ring) return 0;
    return ring->next_sequence > INPUT_TRACE_CAPACITY
        ? ring->next_sequence - INPUT_TRACE_CAPACITY : 0;
}
void input_trace_add(input_trace_ring_t *ring, uint8_t stage, uint8_t kind,
                     uint32_t timestamp_us, const uint8_t *data, uint8_t length)
{
    if (!ring || !ring->enabled || !data || !length || length > INPUT_TRACE_PAYLOAD_MAX)
        return;
    if (stage != INPUT_TRACE_STAGE_RECEIVED && stage != INPUT_TRACE_STAGE_QUEUED)
        return;
    if (kind < INPUT_TRACE_KIND_KEYBOARD || kind > INPUT_TRACE_KIND_CONSUMER)
        return;
    if (ring->next_sequence >= INPUT_TRACE_CAPACITY) ++ring->overwritten;
    input_trace_event_t *event = &ring->entries[ring->next_sequence % INPUT_TRACE_CAPACITY];
    memset(event, 0, sizeof(*event));
    event->version = 1;
    event->stage = stage;
    event->kind = kind;
    event->length = length;
    event->timestamp_us = timestamp_us;
    memcpy(event->payload, data, length);
    ++ring->next_sequence;
}
bool input_trace_read(const input_trace_ring_t *ring, uint32_t sequence,
                      input_trace_event_t *out)
{
    if (!ring || !out || sequence < input_trace_oldest(ring) ||
        sequence >= ring->next_sequence)
        return false;
    *out = ring->entries[sequence % INPUT_TRACE_CAPACITY];
    return true;
}
