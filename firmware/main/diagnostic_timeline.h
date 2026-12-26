#pragma once
/* Physical-confirmed diagnostic capture/playback, independent of movement
 * macros and XInput. Only existing physical native HID samples can be replayed. */
#include <stdbool.h>
#include <stdint.h>
#include "input_state.h"

#define DIAG_TIMELINE_CAPACITY 128u
#define DIAG_TIMELINE_MAX_US 5000000u

typedef enum {
    DIAG_TIMELINE_EMPTY = 0,
    DIAG_TIMELINE_CAPTURING = 1,
    DIAG_TIMELINE_READY = 2,
    DIAG_TIMELINE_PLAYING = 3
} diag_timeline_mode_t;

typedef struct {
    uint32_t offset_us;
    hid_input_state_t state;
} diag_timeline_event_t;

typedef struct {
    diag_timeline_event_t events[DIAG_TIMELINE_CAPACITY];
    hid_input_state_t last_physical;
    hid_input_state_t output;
    int64_t capture_start_us;
    int64_t replay_start_us;
    uint16_t count;
    uint16_t cursor;
    uint8_t mode;
    uint8_t cancelled;
    bool have_last;
    bool release_pending;
} diag_timeline_t;

bool diag_timeline_physical_neutral(const hid_input_state_t *state);
void diag_timeline_init(diag_timeline_t *t);
bool diag_timeline_begin_capture(diag_timeline_t *t, int64_t now);
void diag_timeline_record(diag_timeline_t *t, const hid_input_state_t *physical,
                          int64_t now);
void diag_timeline_stop_capture(diag_timeline_t *t, int64_t now);
bool diag_timeline_begin_replay(diag_timeline_t *t, int64_t now,
                                bool physical_neutral);
void diag_timeline_cancel(diag_timeline_t *t, bool clear);
/* Returns true when a playback state/neutral release overrides physical HID.
 * Captured relative motion is emitted once, never repeated in idle ticks. */
bool diag_timeline_step(diag_timeline_t *t, int64_t now, bool physical_activity,
                        bool usb_ready, hid_input_state_t *output);

/* Board API, synchronized across mapper and BLE tasks. */
void diagnostic_timeline_status(uint8_t packet[12]);
bool diagnostic_timeline_command(uint8_t command);
bool diagnostic_timeline_process(const hid_input_state_t *physical, int64_t now,
                                 bool native_ready, bool new_edges,
                                 hid_input_state_t *out);
void diagnostic_timeline_capture_input(const hid_input_state_t *physical,
                                       int64_t now);
void diagnostic_timeline_abort_session(void);
