#pragma once
/* Local, bounded device-side USB input/output trace for diagnostics.
 * Trace records must never be interpreted as commands or replayed as inputs.
 * The timestamp is lower 32 bits of esp_timer_get_time(); a capture should be
 * limited to <71 minutes, and latency calculations must unwrap at rollover. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define INPUT_TRACE_CAPACITY 256u
#define INPUT_TRACE_PAYLOAD_MAX 12u
#define INPUT_TRACE_PACKET_LEN 20u

typedef enum {
    INPUT_TRACE_STAGE_RECEIVED = 1,
    INPUT_TRACE_STAGE_QUEUED = 2
} input_trace_stage_t;
typedef enum {
    INPUT_TRACE_KIND_KEYBOARD = 1,
    INPUT_TRACE_KIND_MOUSE = 2,
    INPUT_TRACE_KIND_CONSUMER = 3
} input_trace_kind_t;
typedef struct {
    uint8_t version;
    uint8_t stage;
    uint8_t kind;
    uint8_t length;
    uint32_t timestamp_us;
    uint8_t payload[INPUT_TRACE_PAYLOAD_MAX];
} input_trace_event_t;
typedef struct {
    input_trace_event_t entries[INPUT_TRACE_CAPACITY];
    uint32_t next_sequence;
    uint32_t overwritten;
    bool enabled;
} input_trace_ring_t;

/* This ring is not internally synchronized. Firmware wraps it with a spinlock.
 * Serial lookup is stable for snapshot entries not yet overwritten. */
void input_trace_reset(input_trace_ring_t *ring);
void input_trace_enable(input_trace_ring_t *ring, bool enabled);
void input_trace_add(input_trace_ring_t *ring, uint8_t stage, uint8_t kind,
                     uint32_t timestamp_us, const uint8_t *data, uint8_t length);
uint32_t input_trace_oldest(const input_trace_ring_t *ring);
bool input_trace_read(const input_trace_ring_t *ring, uint32_t sequence,
                      input_trace_event_t *out);

/* Firmware API; only built on the USB device board. */
typedef struct hid_input_state hid_input_state_unused_t;
void input_trace_record_input(uint8_t stage, const uint8_t *bytes, uint8_t length,
                              uint8_t kind);
void input_trace_get_status(uint8_t packet[16]);
void input_trace_set_enabled(bool enabled);
void input_trace_clear(void);
bool input_trace_get_event(uint32_t sequence, uint8_t packet[INPUT_TRACE_PACKET_LEN]);
