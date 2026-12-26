#include "diagnostic_timeline.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static diag_timeline_t s_timeline;
static portMUX_TYPE s_timeline_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_native_ready;
static bool s_physical_neutral = true;
static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
void diagnostic_timeline_status(uint8_t packet[12])
{
    memset(packet, 0, 12);
    taskENTER_CRITICAL(&s_timeline_mux);
    packet[0] = 1;
    packet[1] = s_timeline.mode;
    put16(packet + 2, s_timeline.count);
    put16(packet + 4, s_timeline.cursor);
    uint32_t ms = s_timeline.count ?
        s_timeline.events[s_timeline.count - 1].offset_us / 1000u : 0;
    packet[6] = (uint8_t)ms;
    packet[7] = (uint8_t)(ms >> 8);
    packet[8] = (uint8_t)(ms >> 16);
    packet[9] = (uint8_t)(ms >> 24);
    packet[10] = s_timeline.cancelled;
    packet[11] = (s_native_ready ? 1u : 0u) | (s_physical_neutral ? 2u : 0u);
    taskEXIT_CRITICAL(&s_timeline_mux);
}
bool diagnostic_timeline_command(uint8_t command)
{
    const int64_t now = esp_timer_get_time();
    bool ok = false;
    taskENTER_CRITICAL(&s_timeline_mux);
    switch (command) {
    case 1: /* record */
        if (s_native_ready) ok = diag_timeline_begin_capture(&s_timeline, now);
        break;
    case 2: /* stop recording */
        if (s_timeline.mode == DIAG_TIMELINE_CAPTURING) {
            diag_timeline_stop_capture(&s_timeline, now);
            ok = true;
        }
        break;
    case 3: /* replay */
        if (s_native_ready)
            ok = diag_timeline_begin_replay(&s_timeline, now, s_physical_neutral);
        break;
    case 4: /* cancel */
        diag_timeline_cancel(&s_timeline, false);
        ok = true;
        break;
    case 5: /* clear */
        diag_timeline_cancel(&s_timeline, true);
        ok = true;
        break;
    default: break;
    }
    taskEXIT_CRITICAL(&s_timeline_mux);
    return ok;
}
bool diagnostic_timeline_process(const hid_input_state_t *physical, int64_t now,
                                 bool native_ready, bool new_edges,
                                 hid_input_state_t *out)
{
    if (!physical || !out) return false;
    taskENTER_CRITICAL(&s_timeline_mux);
    s_native_ready = native_ready;
    s_physical_neutral = diag_timeline_physical_neutral(physical) && !new_edges;
    if (!native_ready && (s_timeline.mode == DIAG_TIMELINE_CAPTURING ||
                          s_timeline.mode == DIAG_TIMELINE_PLAYING))
        diag_timeline_cancel(&s_timeline, false);
    const bool playing = diag_timeline_step(&s_timeline, now,
        !s_physical_neutral, native_ready, out);
    taskEXIT_CRITICAL(&s_timeline_mux);
    return playing;
}
void diagnostic_timeline_capture_input(const hid_input_state_t *physical,
                                       int64_t now)
{
    taskENTER_CRITICAL(&s_timeline_mux);
    diag_timeline_record(&s_timeline, physical, now);
    taskEXIT_CRITICAL(&s_timeline_mux);
}
void diagnostic_timeline_abort_session(void)
{
    taskENTER_CRITICAL(&s_timeline_mux);
    diag_timeline_cancel(&s_timeline, true);
    taskEXIT_CRITICAL(&s_timeline_mux);
}
