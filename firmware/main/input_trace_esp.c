/* Two-boundary trace, timestamps from the same pad ESP32 clock. */
#include "input_trace.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static input_trace_ring_t s_trace;
static portMUX_TYPE s_trace_mux = portMUX_INITIALIZER_UNLOCKED;
static void put32(uint8_t *p, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(n >> (i * 8));
}
void input_trace_record_input(uint8_t stage, const uint8_t *bytes, uint8_t length,
                              uint8_t kind)
{
    if (!bytes || length > INPUT_TRACE_PAYLOAD_MAX || !length) return;
    const uint32_t now = (uint32_t)esp_timer_get_time();
    taskENTER_CRITICAL(&s_trace_mux);
    input_trace_add(&s_trace, stage, kind, now, bytes, length);
    taskEXIT_CRITICAL(&s_trace_mux);
}
void input_trace_get_status(uint8_t packet[16])
{
    memset(packet, 0, 16);
    taskENTER_CRITICAL(&s_trace_mux);
    packet[0] = 1;
    packet[1] = s_trace.enabled ? 1 : 0;
    packet[2] = (uint8_t)INPUT_TRACE_CAPACITY;
    packet[3] = (uint8_t)(INPUT_TRACE_CAPACITY >> 8);
    put32(packet + 4, input_trace_oldest(&s_trace));
    put32(packet + 8, s_trace.next_sequence);
    put32(packet + 12, s_trace.overwritten);
    taskEXIT_CRITICAL(&s_trace_mux);
}
void input_trace_set_enabled(bool enabled)
{
    taskENTER_CRITICAL(&s_trace_mux);
    input_trace_enable(&s_trace, enabled);
    taskEXIT_CRITICAL(&s_trace_mux);
}
void input_trace_clear(void)
{
    taskENTER_CRITICAL(&s_trace_mux);
    /* Explicit new capture session, never silently reset the enable state. */
    const bool enabled = s_trace.enabled;
    input_trace_reset(&s_trace);
    input_trace_enable(&s_trace, enabled);
    taskEXIT_CRITICAL(&s_trace_mux);
}
bool input_trace_get_event(uint32_t sequence, uint8_t packet[INPUT_TRACE_PACKET_LEN])
{
    input_trace_event_t event;
    taskENTER_CRITICAL(&s_trace_mux);
    const bool valid = input_trace_read(&s_trace, sequence, &event);
    taskEXIT_CRITICAL(&s_trace_mux);
    if (!valid) return false;
    packet[0] = event.version;
    packet[1] = event.stage;
    packet[2] = event.kind;
    packet[3] = event.length;
    put32(packet + 4, event.timestamp_us);
    memcpy(packet + 8, event.payload, sizeof(event.payload));
    return true;
}
