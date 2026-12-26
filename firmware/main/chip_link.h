/*
 * Inter-chip link for the split bridge on an ESP Thread Border Router board.
 *
 * That board carries an ESP32-S3 and an ESP32-H2 wired together with UART and SPI. We use
 * it to split the three BLE links across two radios:
 *
 *   H2  (sender)   : BLE central for the mouse          -> UART -> S3
 *   S3  (receiver) : BLE central for the keyboard + BLE peripheral pad for the PC
 *
 * Why UART and not SPI. A mouse frame is 11 bytes; at 921600 baud that is ~119 us on the
 * wire, against a 15 ms BLE connection interval - four orders of magnitude apart, so the
 * transport is not the latency term. SPI would add a master that has to poll, or a
 * handshake line, to carry the same 11 bytes; the events here are asynchronous and tiny,
 * which is exactly what a UART is for. The gain of this split is radio time, not baud.
 *
 * The baseline link is one-way. Optional bidirectional builds require a second
 * crossover TX->RX wire for explicit control messages and USB HID output reports.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialises the UART and starts the task for the configured mode. Call once. */
esp_err_t chip_link_start(void);

/*
 * Sender only: queue one decoded mouse report for the host chip. Safe to call from the
 * NimBLE host task - it only posts to a queue and never blocks, because blocking that
 * task would stall the very BLE link the report came from.
 *
 * Deltas are per report, not accumulated: the receiver does the accumulating, exactly as
 * a local mouse would have it done in ble_hid_host. Mouse button state is absolute and is
 * refreshed with every keepalive so a dropped final release self-heals.
 *
 * Wire frames carry an 8-bit sequence number. The receiver logs sequence gaps separately
 * from CRC failures, making dropped valid frames observable.
 */
void chip_link_send_mouse(uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel);

/*
 * Sender only: absolute keyboard state, boot-protocol layout (modifier bitmap + up to six
 * keycodes). Absolute state is refreshed with every keepalive, so even a lost final
 * release self-heals within one keepalive interval.
 *
 * Only the USB build uses this: on the BLE split bridge the keyboard is local to the host
 * chip and never crosses the wire.
 */
void chip_link_send_keyboard(uint8_t modifiers, const uint8_t keys[6]);

/* Absolute consumer-media key from the physical USB HID host; zero is release. */
void chip_link_send_consumer(uint16_t usage);

/*
 * Sender only: tell the host chip which classes we currently serve. Carried by the keepalive,
 * so the host learns about a device going away even if it was idle at the time.
 */
void chip_link_set_presence(bool mouse, bool keyboard);

/*
 * Sender only: ask the pad chip to switch USB identity - gamepad or keyboard+mouse passthrough.
 *
 * Sent immediately and then repeated with every keepalive. The mode is ABSOLUTE state rather
 * than a toggle command on the wire, which is what makes it robust: a frame lost to noise, or a
 * reset of either chip, corrects itself within one keepalive period instead of leaving the two
 * sides disagreeing about which device is on the bus.
 */
void chip_link_set_mode(bool passthrough);

/* Pad-only, optional two-wire control: forward HID keyboard LED output bits to
 * physical boot keyboards. No-op in one-wire builds. */
void chip_link_send_keyboard_leds(uint8_t leds);
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_RECEIVER
/* Queue HID Output/Feature SET_REPORT on the physical proxy interface. */
bool chip_link_proxy_send_set_report(uint8_t address, uint8_t iface,
                                    uint8_t report_type, uint8_t report_id,
                                    const uint8_t *payload, uint16_t len);
#endif

/* Sender only: the mode last set, so the caller can toggle without keeping its own copy. */
bool chip_link_mode_is_passthrough(void);

/* Receiver only: whether a frame arrived recently enough (APP_LINK_PEER_TIMEOUT_MS). */
bool chip_link_peer_alive(void);

/* Read-only counters for the onboard BLE diagnostics characteristic. */
typedef struct {
    uint32_t received_frames;
    uint32_t crc_errors;
    uint32_t sequence_gaps;
    uint32_t timeout_events;
    bool peer_alive;
} chip_link_stats_t;
void chip_link_get_stats(chip_link_stats_t *out);

/* Last metadata-only counters from the physical USB input board. */
typedef struct {
    bool available;
    uint8_t interfaces;
    uint16_t reports;
    uint16_t unhandled;
    uint16_t transfer_errors;
    uint16_t age_ms;
} chip_link_host_stats_t;
void chip_link_get_host_stats(chip_link_host_stats_t *out);

#if CONFIG_APP_OTA_RELAY
/* Reliable per-packet remote update writes: no input events or firmware data
 * are accepted without the input board's own physical confirmation button. */
bool chip_link_remote_ota_control(const uint8_t packet[20]);
bool chip_link_remote_ota_data(const uint8_t *packet, uint8_t len);
bool chip_link_remote_ota_status(uint8_t out[20]);
#endif

#ifdef __cplusplus
}
#endif

#if CONFIG_APP_USB_PROXY
/* Optional two-wire generic USB HID report proxy transport. */
bool chip_link_proxy_submit_descriptor(uint8_t slot, uint8_t address, uint8_t iface,
                                       const uint8_t *report_desc, uint16_t len);
/* Identity is captured exclusively from an attached physical HID device. */
bool chip_link_proxy_submit_identity(uint8_t slot, uint8_t address, uint8_t iface,
                                    const uint8_t *metadata, uint16_t len);
void chip_link_proxy_submit_detach(uint8_t slot, uint8_t address, uint8_t iface);
bool chip_link_proxy_submit_raw(uint8_t address, uint8_t iface,
                                const uint8_t *data, uint8_t len);
/* Correlated, bounded asynchronous physical HID class GET_REPORT relay. */
bool chip_link_proxy_send_get_report(uint8_t token, uint8_t address, uint8_t iface,
                                    uint8_t report_type, uint8_t id, uint8_t max_length);
bool chip_link_proxy_submit_get_reply(uint8_t token, uint8_t result,
                                      const uint8_t *data, uint8_t length);
/* Notify the pad that an input report or release may have been lost. */
void chip_link_proxy_fail_safe(void);
#endif
