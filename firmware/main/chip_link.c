/* Inter-chip UART link - see chip_link.h for what this is and why it is a UART. */

#include "chip_link.h"
#include "link_motion_backlog.h"
#include "link_health.h"
#include "host_diag_wire.h"
#if CONFIG_APP_LINK_SENDER && CONFIG_APP_USB_HID_HOST
#include "usb_hid_host.h"
#endif

#include <inttypes.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_APP_OTA_LINK_RX
#include "ota_ble.h"
#endif
#if CONFIG_APP_OTA_RELAY
#include "freertos/semphr.h"
#endif
#if CONFIG_APP_LINK_BACKCHANNEL
#include "link_management.h"
#if CONFIG_APP_USB_PROXY
#include "link_proxy_transport.h"
#include "usb_identity.h"
#endif
#endif

#if CONFIG_APP_LINK_RECEIVER || CONFIG_APP_LINK_SENDER
#if CONFIG_APP_ENABLE_HID_HOST
#include "ble_hid_host.h"
#else
#include "input_state.h"
#endif
#endif

#if !CONFIG_APP_LINK_DISABLED

static const char *TAG = "link";

/*
 * Framing. The receiver has to survive garbage on the wire: the H2's ROM bootloader prints
 * on UART0 at every reset, and on this board that pin goes straight to the S3. So a frame
 * is self-delimiting - two sync bytes, then a CRC over everything that follows them.
 */
#define LINK_SYNC0 0xA5
#define LINK_SYNC1 0x5A

#define LINK_TYPE_MOUSE     0x01 /* buttons u8, dx i16, dy i16, wheel i8         */
#define LINK_TYPE_KEEPALIVE 0x02 /* presence bitmask u8: bit0 mouse, bit1 keyboard */
#define LINK_TYPE_KEYBOARD  0x03 /* modifiers u8, keycodes u8 x6                 */
#define LINK_TYPE_MODE      0x04 /* 0 = gamepad, 1 = passthrough                 */
#define LINK_TYPE_CONSUMER  0x05 /* physical consumer usage u16, zero release  */
#define LINK_TYPE_HOST_STATS 0x06 /* read-only USB host metadata, 8 bytes       */
#define LINK_TYPE_MGMT_REQUEST 0x10 /* versioned internal capabilities query   */
#define LINK_TYPE_MGMT_REPLY   0x11 /* correlated internal capabilities reply  */
#define LINK_TYPE_KEYBOARD_LEDS 0x31 /* pad -> input host keyboard LEDs u8         */
#define LINK_TYPE_PROXY_GET_REQUEST 0x34 /* pad -> physical host class GET_REPORT */
#define LINK_TYPE_PROXY_SET_REPORT 0x33 /* pad -> host HID output/feature control  */
#define LINK_TYPE_PROXY_RAW 0x44 /* host -> pad raw HID report chunks           */
#define LINK_TYPE_PROXY_GET_REPLY 0x46 /* host -> pad bounded GET_REPORT data */
#define LINK_TYPE_PROXY_FAULT 0x47 /* host -> pad force raw-HID release/re-enumerate */
#if CONFIG_APP_OTA_LINK_RX || CONFIG_APP_OTA_RELAY
#define LINK_TYPE_OTA_CTRL 0x50 /* pad -> input, 20-byte OTA control          */
#define LINK_TYPE_OTA_DATA 0x51 /* pad -> input, offset + up to 16 bytes      */
#define LINK_TYPE_OTA_ACK  0x52 /* input -> pad, status/result                */
#endif

#define LINK_PRESENT_MOUSE    0x01
#define LINK_PRESENT_KEYBOARD 0x02

#if CONFIG_APP_USB_PROXY
#define LINK_PAYLOAD_MAX LINK_PROXY_FRAME_LIMIT
#else
#define LINK_PAYLOAD_MAX 8
#endif
/* sync(2), type, sequence, length, payload, CRC */
#define LINK_FRAME_MAX   (2 + 1 + 1 + 1 + LINK_PAYLOAD_MAX + 1)

#define LINK_KEEPALIVE_MS 250

/* CRC-8, polynomial 0x07 (ATM/ITU). Small, table-free, and plenty for 10-byte frames on a
 * 10 cm PCB trace - we need to reject boot chatter, not correct bit errors. */
static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static esp_err_t link_uart_init(void)
{
    const uart_config_t cfg = {
        .baud_rate = CONFIG_APP_LINK_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    /*
     * A TX ring buffer is requested so that uart_write_bytes() copies and returns instead
     * of spinning until the FIFO drains. The sender task must never sit in the driver: it
     * is fed from the BLE event path.
     */
    esp_err_t err = uart_driver_install(CONFIG_APP_LINK_UART_PORT, 512, 512, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }
    err = uart_param_config(CONFIG_APP_LINK_UART_PORT, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_param_config failed: %s", esp_err_to_name(err));
        return err;
    }
    err = uart_set_pin(CONFIG_APP_LINK_UART_PORT, CONFIG_APP_LINK_TX_GPIO,
                       CONFIG_APP_LINK_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_set_pin(tx=%d rx=%d) failed: %s", CONFIG_APP_LINK_TX_GPIO,
                 CONFIG_APP_LINK_RX_GPIO, esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "UART%d up: tx=GPIO%d rx=GPIO%d %d baud", CONFIG_APP_LINK_UART_PORT,
             CONFIG_APP_LINK_TX_GPIO, CONFIG_APP_LINK_RX_GPIO, CONFIG_APP_LINK_BAUD);
    return ESP_OK;
}

#endif /* !CONFIG_APP_LINK_DISABLED */

/* ------------------------------------------------------------------------ sender */

#if CONFIG_APP_LINK_SENDER

typedef struct {
    uint8_t type; /* LINK_TYPE_MOUSE or LINK_TYPE_KEYBOARD */
    union {
        struct {
            uint8_t buttons;
            int16_t dx;
            int16_t dy;
            int8_t wheel;
        } mouse;
        struct {
            uint8_t modifiers;
            uint8_t keys[6];
        } kbd;
        uint16_t consumer;
#if CONFIG_APP_OTA_LINK_RX
        struct {
            uint8_t token, result;
            uint8_t status[20];
        } ota;
#endif
#if CONFIG_APP_USB_PROXY
        struct {
            uint8_t address, interface_num, length;
            uint8_t data[64];
        } raw;
        struct {
            uint8_t token, status, length;
            uint8_t data[64];
        } get;
#endif
    };
} link_evt_t;

static QueueHandle_t s_tx_queue;
static uint32_t s_sent_frames;
static uint32_t s_dropped;
static uint32_t s_queue_spills;
static link_motion_backlog_t s_mouse_backlog;
static portMUX_TYPE s_mouse_backlog_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_mouse_backlog_pending;
static volatile uint8_t s_presence;
static uint8_t s_tx_seq;
#if CONFIG_APP_LINK_BACKCHANNEL
static volatile uint8_t s_pending_mgmt_id;
static volatile uint32_t s_management_responses;
static volatile uint8_t s_peer_capabilities;
#endif

#if CONFIG_APP_USB_PROXY
static bool frame_send(uint8_t type, const uint8_t *payload, uint8_t len);
static uint8_t s_proxy_stage_buf[LINK_PROXY_CAPACITY];
static link_proxy_tx_t s_proxy_tx;
static uint8_t s_proxy_next_token;
static uint8_t s_proxy_next_raw_token;
static volatile bool s_proxy_fail_safe;
void chip_link_proxy_fail_safe(void)
{
    s_proxy_fail_safe = true;
}
static volatile bool s_proxy_ack_pending;
static volatile uint8_t s_proxy_ack_token, s_proxy_ack_code;
static portMUX_TYPE s_proxy_descriptor_mux = portMUX_INITIALIZER_UNLOCKED;
/* Ordered snapshots are critical: one shared staging buffer silently
 * overwrote descriptors when two physical interfaces appeared together. */
#define PROXY_STAGE_LIMIT 4u
static struct {
    uint8_t bytes[LINK_PROXY_CAPACITY];
    uint16_t length;
    uint8_t kind, slot;
} s_proxy_stage[PROXY_STAGE_LIMIT];
static uint8_t s_proxy_stage_head, s_proxy_stage_tail, s_proxy_stage_count;
static volatile bool s_proxy_descriptor_pending;
static bool proxy_stage(uint8_t slot, uint8_t address, uint8_t iface,
                        uint8_t kind, const uint8_t *data, uint16_t len)
{
    if (slot >= 2 || len > LINK_PROXY_CAPACITY - 2 ||
        (len && !data)) return false;
    bool accepted = false;
    taskENTER_CRITICAL(&s_proxy_descriptor_mux);
    if (s_proxy_stage_count < PROXY_STAGE_LIMIT) {
        const uint8_t index = s_proxy_stage_tail;
        s_proxy_stage[index].bytes[0] = address;
        s_proxy_stage[index].bytes[1] = iface;
        if (len) memcpy(s_proxy_stage[index].bytes + 2, data, len);
        s_proxy_stage[index].length = len + 2;
        s_proxy_stage[index].kind = kind;
        s_proxy_stage[index].slot = slot;
        s_proxy_stage_tail = (index + 1u) % PROXY_STAGE_LIMIT;
        ++s_proxy_stage_count;
        s_proxy_descriptor_pending = true;
        accepted = true;
    }
    taskEXIT_CRITICAL(&s_proxy_descriptor_mux);
    return accepted;
}
bool chip_link_proxy_submit_identity(uint8_t slot, uint8_t address, uint8_t iface,
                                    const uint8_t *metadata, uint16_t len)
{
    return metadata && len && len <= USB_IDENTITY_WIRE_MAX &&
           proxy_stage(slot, address, iface, LINK_PROXY_KIND_IDENTITY, metadata, len);
}
bool chip_link_proxy_submit_descriptor(uint8_t slot, uint8_t address, uint8_t iface,
                                       const uint8_t *report_desc, uint16_t len)
{
    const bool valid = report_desc && len && len <= LINK_PROXY_CAPACITY - 2;
    if (!valid) return false;
    const bool accepted = proxy_stage(slot, address, iface,
                                      LINK_PROXY_KIND_DESCRIPTOR, report_desc, len);
    if (!accepted) chip_link_proxy_fail_safe();
    return accepted;
}
void chip_link_proxy_submit_detach(uint8_t slot, uint8_t address, uint8_t iface)
{
    if (!proxy_stage(slot, address, iface, LINK_PROXY_KIND_DETACH, NULL, 0)) {
        ESP_LOGE(TAG, "proxy detach staging full slot=%u addr=%u iface=%u",
                 slot, address, iface);
        chip_link_proxy_fail_safe();
    }
}
bool chip_link_proxy_submit_raw(uint8_t address, uint8_t iface,
                                const uint8_t *data, uint8_t len)
{
    if (!s_tx_queue || !data || !len || len > 64) return false;
    link_evt_t event = {.type = LINK_TYPE_PROXY_RAW};
    event.raw.address = address;
    event.raw.interface_num = iface;
    event.raw.length = len;
    memcpy(event.raw.data, data, len);
    if (xQueueSend(s_tx_queue, &event, 0) != pdTRUE) {
        ++s_dropped;
        chip_link_proxy_fail_safe();
        return false;
    }
    return true;
}
bool chip_link_proxy_submit_get_reply(uint8_t token, uint8_t status,
                                      const uint8_t *data, uint8_t length)
{
    if (!s_tx_queue || length > 64 || (length && !data) ||
        (status && length)) return false;
    link_evt_t event = {.type = LINK_TYPE_PROXY_GET_REPLY};
    event.get.token = token;
    event.get.status = status;
    event.get.length = length;
    if (length) memcpy(event.get.data, data, length);
    if (xQueueSend(s_tx_queue, &event, 0) != pdTRUE) {
        ++s_dropped;
        return false;
    }
    return true;
}
static void proxy_send_snapshot_tick(int64_t now)
{
    if (s_proxy_ack_pending) {
        uint8_t ack[2] = {s_proxy_ack_token, s_proxy_ack_code};
        s_proxy_ack_pending = false;
        const uint8_t was = s_proxy_tx.state;
        const bool completed = link_proxy_tx_ack(&s_proxy_tx, ack, sizeof(ack));
        if (was == 4 && !completed && s_proxy_tx.state == 0)
            chip_link_proxy_fail_safe();
    }
    if (!s_proxy_tx.state && s_proxy_descriptor_pending) {
        uint16_t length;
        uint8_t kind, slot;
        taskENTER_CRITICAL(&s_proxy_descriptor_mux);
        const uint8_t index = s_proxy_stage_head;
        length = s_proxy_stage[index].length;
        kind = s_proxy_stage[index].kind;
        slot = s_proxy_stage[index].slot;
        memcpy(s_proxy_stage_buf, s_proxy_stage[index].bytes, length);
        s_proxy_stage_head = (index + 1u) % PROXY_STAGE_LIMIT;
        --s_proxy_stage_count;
        s_proxy_descriptor_pending = s_proxy_stage_count != 0;
        taskEXIT_CRITICAL(&s_proxy_descriptor_mux);
        (void)link_proxy_tx_start(&s_proxy_tx, ++s_proxy_next_token,
                                  kind, slot, s_proxy_stage_buf, length);
    }
    uint8_t type, payload[LINK_PROXY_FRAME_LIMIT], len;
    const uint8_t was = s_proxy_tx.state;
    if (link_proxy_tx_poll(&s_proxy_tx, (uint32_t)(now / 1000),
                           &type, payload, &len)) {
        (void)frame_send(type, payload, len);
    } else if (was == 4 && s_proxy_tx.state == 0) {
        /* Descriptor/detach retries exhausted; the pad may hold stale keys. */
        chip_link_proxy_fail_safe();
    }
}
#endif
static uint8_t s_latest_mouse_buttons;
static uint8_t s_latest_keyboard_mods;
static uint8_t s_latest_keyboard_keys[6];
static bool s_have_keyboard_state;
static uint16_t s_latest_consumer;
static bool s_have_consumer_state;

void chip_link_set_presence(bool mouse, bool keyboard)
{
    s_presence = (uint8_t)((mouse ? LINK_PRESENT_MOUSE : 0) |
                           (keyboard ? LINK_PRESENT_KEYBOARD : 0));
}

#if CONFIG_APP_USB_PASSTHROUGH
static volatile uint8_t s_mode; /* 0 = gamepad, 1 = passthrough */

void chip_link_set_mode(bool passthrough)
{
    s_mode = passthrough ? 1 : 0;
#if CONFIG_APP_USB_PROXY
    /* A lost raw report latches fail-closed until the user explicitly returns
     * to XInput, then re-enters native mode. Avoid automatically rearming
     * a possibly stuck input session. */
    if (!passthrough) s_proxy_fail_safe = false;
#endif
    /*
     * Sent immediately so the switch feels instant, and then repeated with every keepalive by
     * the sender task. The repetition is what makes it robust: the mode is ABSOLUTE state, so
     * a frame lost to line noise or to a reset of the other chip corrects itself within
     * 250 ms instead of leaving the two chips disagreeing about which identity is on the bus.
     */
    if (s_tx_queue) {
        link_evt_t evt = {.type = LINK_TYPE_MODE};
        evt.kbd.modifiers = s_mode; /* reuse the byte; the frame carries one payload octet */
        if (xQueueSend(s_tx_queue, &evt, 0) != pdTRUE) {
            s_dropped++;
        }
    }
}

bool chip_link_mode_is_passthrough(void)
{
    return s_mode != 0;
}
#endif /* CONFIG_APP_USB_PASSTHROUGH */

static int16_t clamp16(int32_t v)
{
    if (v > INT16_MAX) {
        return INT16_MAX;
    }
    if (v < INT16_MIN) {
        return INT16_MIN;
    }
    return (int16_t)v;
}

void chip_link_send_keyboard(uint8_t modifiers, const uint8_t keys[6])
{
    s_latest_keyboard_mods = modifiers;
    memcpy(s_latest_keyboard_keys, keys, sizeof(s_latest_keyboard_keys));
    s_have_keyboard_state = true;
    if (!s_tx_queue) {
        return;
    }
    link_evt_t evt = {.type = LINK_TYPE_KEYBOARD};
    evt.kbd.modifiers = modifiers;
    memcpy(evt.kbd.keys, keys, sizeof(evt.kbd.keys));
    if (xQueueSend(s_tx_queue, &evt, 0) != pdTRUE) {
        s_dropped++;
    }
}

void chip_link_send_consumer(uint16_t usage)
{
    s_latest_consumer = usage;
    s_have_consumer_state = true;
    if (!s_tx_queue) return;
    link_evt_t evt = {.type = LINK_TYPE_CONSUMER};
    evt.consumer = usage;
    if (xQueueSend(s_tx_queue, &evt, 0) != pdTRUE) s_dropped++;
}

void chip_link_send_mouse(uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel)
{
    s_latest_mouse_buttons = buttons;
    if (!s_tx_queue) {
        return;
    }
    link_evt_t evt = {.type = LINK_TYPE_MOUSE};
    evt.mouse.buttons = buttons;
    evt.mouse.dx = clamp16(dx);
    evt.mouse.dy = clamp16(dy);
    evt.mouse.wheel = (int8_t)(wheel > 127 ? 127 : (wheel < -128 ? -128 : wheel));
    /* Do not block callbacks or discard relative movement on queue saturation. */
    bool queued = false;
    if (!s_mouse_backlog_pending) {
        queued = xQueueSend(s_tx_queue, &evt, 0) == pdTRUE;
        if (!queued) {
            s_queue_spills++;
        }
    }
    const int32_t remaining_x = queued ? dx - evt.mouse.dx : dx;
    const int32_t remaining_y = queued ? dy - evt.mouse.dy : dy;
    const int32_t remaining_w = queued ? wheel - evt.mouse.wheel : wheel;
    if (remaining_x || remaining_y || remaining_w) {
        taskENTER_CRITICAL(&s_mouse_backlog_mux);
        link_motion_backlog_add(&s_mouse_backlog, remaining_x, remaining_y, remaining_w);
        s_mouse_backlog_pending = true;
        taskEXIT_CRITICAL(&s_mouse_backlog_mux);
    }
}

static bool frame_send(uint8_t type, const uint8_t *payload, uint8_t len)
{
    uint8_t buf[LINK_FRAME_MAX];
    const uint8_t seq = s_tx_seq++;
    buf[0] = LINK_SYNC0;
    buf[1] = LINK_SYNC1;
    buf[2] = type;
    buf[3] = seq;
    buf[4] = len;
    if (len) {
        memcpy(&buf[5], payload, len);
    }
    buf[5 + len] = crc8(&buf[2], (size_t)len + 3);
    const int expected = (int)len + 6;
    const int written = uart_write_bytes(CONFIG_APP_LINK_UART_PORT, (const char *)buf, expected);
    if (written == expected) {
        s_sent_frames++;
    } else {
        s_dropped++;
        ESP_LOGW(TAG, "short UART write: %d/%d", written, expected);
    }
    return written == expected;
}

static void flush_mouse_backlog(void)
{
    link_motion_packet_t delta;
    taskENTER_CRITICAL(&s_mouse_backlog_mux);
    const bool have_data = link_motion_backlog_take(&s_mouse_backlog, &delta);
    s_mouse_backlog_pending = link_motion_backlog_has_data(&s_mouse_backlog);
    taskEXIT_CRITICAL(&s_mouse_backlog_mux);
    if (!have_data) {
        return;
    }

    const uint8_t payload[6] = {
        s_latest_mouse_buttons,
        (uint8_t)(delta.dx & 0xff), (uint8_t)((delta.dx >> 8) & 0xff),
        (uint8_t)(delta.dy & 0xff), (uint8_t)((delta.dy >> 8) & 0xff),
        (uint8_t)delta.wheel,
    };
    if (!frame_send(LINK_TYPE_MOUSE, payload, sizeof(payload))) {
        taskENTER_CRITICAL(&s_mouse_backlog_mux);
        link_motion_backlog_add(&s_mouse_backlog, delta.dx, delta.dy, delta.wheel);
        s_mouse_backlog_pending = true;
        taskEXIT_CRITICAL(&s_mouse_backlog_mux);
    }
}

static void sender_task(void *arg)
{
    (void)arg;
    int64_t last_keepalive_us = 0;
#if CONFIG_APP_USB_PROXY
    int64_t last_proxy_fault_us = 0;
#endif
#if CONFIG_APP_USB_HID_HOST
    int64_t last_host_stats_us = 0;
#endif
    int64_t last_stat_us = esp_timer_get_time();
    uint32_t stat_frames = 0;
#if CONFIG_APP_LINK_BACKCHANNEL
    int64_t last_management_us = 0;
#endif

    for (;;) {
#if CONFIG_APP_USB_PROXY
        if (s_proxy_fail_safe) {
            const int64_t current = esp_timer_get_time();
            if (current - last_proxy_fault_us >= 250000) {
                last_proxy_fault_us = current;
                const uint8_t reason = 1; /* source report lost */
                (void)frame_send(LINK_TYPE_PROXY_FAULT, &reason, sizeof(reason));
            }
        }
#endif
        link_evt_t evt;
        /* Wake either on an event or on the keepalive deadline, whichever comes first. */
        if (xQueueReceive(s_tx_queue, &evt,
                          s_mouse_backlog_pending
#if CONFIG_APP_USB_PROXY
                            || s_proxy_tx.state || s_proxy_descriptor_pending
#endif
                            ? pdMS_TO_TICKS(1) : pdMS_TO_TICKS(LINK_KEEPALIVE_MS)) == pdTRUE) {
            if (evt.type == LINK_TYPE_MOUSE) {
                uint8_t p[6];
                p[0] = evt.mouse.buttons;
                p[1] = (uint8_t)(evt.mouse.dx & 0xff);
                p[2] = (uint8_t)((evt.mouse.dx >> 8) & 0xff);
                p[3] = (uint8_t)(evt.mouse.dy & 0xff);
                p[4] = (uint8_t)((evt.mouse.dy >> 8) & 0xff);
                p[5] = (uint8_t)evt.mouse.wheel;
                frame_send(LINK_TYPE_MOUSE, p, sizeof(p));

#if CONFIG_APP_USB_PROXY
            } else if (evt.type == LINK_TYPE_PROXY_RAW) {
                /* Limit source reports to 64 bytes, matching the Full-Speed HID
                 * endpoint used by the pad. Each chunk carries an offset, and
                 * the pad reassembles only sequential chunks for one source. */
                const uint8_t serial = ++s_proxy_next_raw_token;
                for (uint8_t off = 0; off < evt.raw.length;) {
                    const uint8_t n = (evt.raw.length - off > LINK_PROXY_FRAME_LIMIT - 6)
                                        ? LINK_PROXY_FRAME_LIMIT - 6
                                        : (uint8_t)(evt.raw.length - off);
                    uint8_t chunk[LINK_PROXY_FRAME_LIMIT] = {
                        evt.raw.address, evt.raw.interface_num, serial,
                        evt.raw.length, off, n
                    };
                    memcpy(chunk + 6, evt.raw.data + off, n);
                    (void)frame_send(LINK_TYPE_PROXY_RAW, chunk, (uint8_t)(n + 6));
                    off += n;
                }
            } else if (evt.type == LINK_TYPE_PROXY_GET_REPLY) {
                /* Reply chunks are sequential and correlated with one token.
                 * An error response contains only the fixed header. */
                if (!evt.get.length) {
                    const uint8_t error[5] = {evt.get.token, evt.get.status, 0, 0, 0};
                    (void)frame_send(LINK_TYPE_PROXY_GET_REPLY, error, sizeof(error));
                } else {
                    for (uint8_t off = 0; off < evt.get.length;) {
                        const uint8_t n = evt.get.length - off > LINK_PROXY_FRAME_LIMIT - 5
                            ? LINK_PROXY_FRAME_LIMIT - 5 : (uint8_t)(evt.get.length - off);
                        uint8_t bytes[LINK_PROXY_FRAME_LIMIT] = {
                            evt.get.token, evt.get.status, evt.get.length, off, n
                        };
                        memcpy(bytes + 5, evt.get.data + off, n);
                        (void)frame_send(LINK_TYPE_PROXY_GET_REPLY, bytes, n + 5);
                        off += n;
                    }
                }
#endif

#if CONFIG_APP_OTA_LINK_RX
            } else if (evt.type == LINK_TYPE_OTA_ACK) {
                uint8_t packet[22] = {evt.ota.token, evt.ota.result};
                memcpy(packet + 2, evt.ota.status, 20);
                (void)frame_send(LINK_TYPE_OTA_ACK, packet, sizeof(packet));
#endif
            } else if (evt.type == LINK_TYPE_CONSUMER) {
                const uint8_t cp[2] = {(uint8_t)evt.consumer,
                                       (uint8_t)(evt.consumer >> 8)};
                frame_send(LINK_TYPE_CONSUMER, cp, sizeof(cp));
            } else if (evt.type == LINK_TYPE_KEYBOARD) {
                uint8_t p[7];
                p[0] = evt.kbd.modifiers;
                memcpy(&p[1], evt.kbd.keys, sizeof(evt.kbd.keys));
                frame_send(LINK_TYPE_KEYBOARD, p, sizeof(p));
#if CONFIG_APP_USB_PASSTHROUGH
            } else if (evt.type == LINK_TYPE_MODE) {
                const uint8_t p = evt.kbd.modifiers;
                frame_send(LINK_TYPE_MODE, &p, 1);
#endif
            }
        }

        /* Queued reports predate spilled movement. Drain them first to avoid
         * reversing the order of a fast mouse flick under queue pressure. */
        if (uxQueueMessagesWaiting(s_tx_queue) == 0) {
            flush_mouse_backlog();
        }

        int64_t now = esp_timer_get_time();
#if CONFIG_APP_USB_PROXY
        proxy_send_snapshot_tick(now);
#endif
#if CONFIG_APP_LINK_BACKCHANNEL
        if (now - last_management_us >= 2000000) {
            last_management_us = now;
            uint8_t request[LINK_MGMT_REQ_LEN];
            const uint8_t id = (uint8_t)(s_pending_mgmt_id + 1);
            s_pending_mgmt_id = id;
            link_mgmt_encode_request(id, request);
            frame_send(LINK_TYPE_MGMT_REQUEST, request, sizeof(request));
        }
#endif
#if CONFIG_APP_USB_HID_HOST
        if (now - last_host_stats_us >= 1000000) {
            last_host_stats_us = now;
            usb_hid_host_stats_t stats;
            usb_hid_host_get_stats(&stats);
            uint8_t data[8];
            host_diag_encode(data, stats.interfaces, stats.reports,
                             stats.unhandled, stats.transfer_errors);
            frame_send(LINK_TYPE_HOST_STATS, data, sizeof(data));
        }
#endif
        if (now - last_keepalive_us >= LINK_KEEPALIVE_MS * 1000) {
            last_keepalive_us = now;
            /*
             * Tells the host chip that we are alive even while nothing moves, and carries
             * which classes we serve.
             *
             * On the BLE split the mouse presence is still derived from the device table, so
             * that branch behaves exactly as before this file learned about keyboards.
             */
            uint8_t present = s_presence;
#if CONFIG_APP_ENABLE_HID_HOST
            present = (uint8_t)(ble_hid_host_device_count() > 0 ? LINK_PRESENT_MOUSE : 0);
#endif
            frame_send(LINK_TYPE_KEEPALIVE, &present, 1);

            /* Absolute held state is refreshed periodically. Relative mouse movement is NOT
             * replayed, but a dropped final key/button release now self-heals within one
             * keepalive interval instead of remaining stuck indefinitely. */
            if ((present & LINK_PRESENT_KEYBOARD) && s_have_keyboard_state) {
                uint8_t kp[7];
                kp[0] = s_latest_keyboard_mods;
                memcpy(&kp[1], s_latest_keyboard_keys, sizeof(s_latest_keyboard_keys));
                frame_send(LINK_TYPE_KEYBOARD, kp, sizeof(kp));
            }
            if ((present & LINK_PRESENT_KEYBOARD) && s_have_consumer_state) {
                const uint8_t cp[2] = {(uint8_t)s_latest_consumer,
                                       (uint8_t)(s_latest_consumer >> 8)};
                frame_send(LINK_TYPE_CONSUMER, cp, sizeof(cp));
            }
            if (present & LINK_PRESENT_MOUSE) {
                uint8_t mp[6] = {0};
                mp[0] = s_latest_mouse_buttons;
                frame_send(LINK_TYPE_MOUSE, mp, sizeof(mp));
            }
#if CONFIG_APP_USB_PASSTHROUGH
            /* Absolute state, resent with every keepalive - see chip_link_set_mode(). */
            {
                const uint8_t m = s_mode;
                frame_send(LINK_TYPE_MODE, &m, 1);
            }
#endif
        }

        if (now - last_stat_us >= 10 * 1000 * 1000) {
            if (s_sent_frames != stat_frames) {
                uint32_t clipped;
                taskENTER_CRITICAL(&s_mouse_backlog_mux);
                clipped = s_mouse_backlog.clipped_events;
                taskEXIT_CRITICAL(&s_mouse_backlog_mux);
                ESP_LOGI(TAG, "sent %" PRIu32 " frames (failed %" PRIu32
                              ", queue spills %" PRIu32 ", motion clips %" PRIu32 ")",
                         s_sent_frames, s_dropped, s_queue_spills, clipped);
                stat_frames = s_sent_frames;
            }
            last_stat_us = now;
        }
    }
}


#if CONFIG_APP_LINK_BACKCHANNEL


#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
static struct {
    uint8_t address, iface, token, report_type, report_id, total, next_offset;
    uint8_t payload[64];
    int64_t last_us;
} s_proxy_set_rx;
static void proxy_set_report_frame(const uint8_t *p, uint8_t len)
{
    if (!p || len < 9 || p[7] != len - 8 || p[5] == 0 ||
        p[5] > sizeof(s_proxy_set_rx.payload) ||
        (unsigned)p[6] + p[7] > p[5] ||
        (p[3] != 2 && p[3] != 3))
        return;
    const int64_t now = esp_timer_get_time();
    if (p[6] == 0) {
        s_proxy_set_rx.address = p[0];
        s_proxy_set_rx.iface = p[1];
        s_proxy_set_rx.token = p[2];
        s_proxy_set_rx.report_type = p[3];
        s_proxy_set_rx.report_id = p[4];
        s_proxy_set_rx.total = p[5];
        s_proxy_set_rx.next_offset = 0;
    }
    if (now - s_proxy_set_rx.last_us > 500000 &&
        p[6] != 0) return;
    if (p[0] != s_proxy_set_rx.address || p[1] != s_proxy_set_rx.iface ||
        p[2] != s_proxy_set_rx.token || p[3] != s_proxy_set_rx.report_type ||
        p[4] != s_proxy_set_rx.report_id || p[5] != s_proxy_set_rx.total ||
        p[6] != s_proxy_set_rx.next_offset) return;
    memcpy(s_proxy_set_rx.payload + p[6], p + 8, p[7]);
    s_proxy_set_rx.next_offset += p[7];
    s_proxy_set_rx.last_us = now;
    if (s_proxy_set_rx.next_offset == s_proxy_set_rx.total) {
        (void)usb_hid_host_request_proxy_set_report(
            s_proxy_set_rx.address, s_proxy_set_rx.iface,
            s_proxy_set_rx.report_type, s_proxy_set_rx.report_id,
            s_proxy_set_rx.payload, s_proxy_set_rx.total);
        s_proxy_set_rx.next_offset = 0;
    }
}
#endif
#if CONFIG_APP_OTA_LINK_RX
static void input_ota_process_frame(uint8_t kind, const uint8_t *payload, uint8_t len)
{
    if (!s_tx_queue || !payload || len < 2 || len > 21) return;
    /* One input-host UART reader owns this cache. Identical retry tokens
     * receive the prior ACK and status, without writing flash twice. */
    static bool previous_valid;
    static uint8_t previous_kind, previous_len;
    static uint8_t previous_bytes[21];
    static uint8_t previous_result, previous_status[20];
    link_evt_t reply = {.type = LINK_TYPE_OTA_ACK};
    reply.ota.token = payload[0];
    const bool duplicate = previous_valid && payload[0] == previous_bytes[0];
    if (duplicate) {
        if (kind == previous_kind && len == previous_len &&
            memcmp(previous_bytes, payload, len) == 0) {
            reply.ota.result = previous_result;
            memcpy(reply.ota.status, previous_status, 20);
        } else {
            reply.ota.result = 1; /* Reused token with incompatible bytes. */
            ota_ble_status(reply.ota.status);
        }
    } else {
        esp_err_t result = ESP_ERR_INVALID_ARG;
        if (kind == LINK_TYPE_OTA_CTRL && len == 21) {
            result = ota_ble_control(payload + 1);
        } else if (kind == LINK_TYPE_OTA_DATA && len >= 6 &&
                   len <= OTA_BLE_CHUNK_MAX + 5) {
            result = ota_ble_data(payload + 1, len - 1);
        }
        reply.ota.result = result == ESP_OK ? 0 : 1;
        ota_ble_status(reply.ota.status);
        previous_valid = true;
        previous_kind = kind;
        previous_len = len;
        memcpy(previous_bytes, payload, len);
        previous_result = reply.ota.result;
        memcpy(previous_status, reply.ota.status, 20);
    }
    if (xQueueSend(s_tx_queue, &reply, pdMS_TO_TICKS(100)) != pdTRUE)
        ESP_LOGE(TAG, "input OTA acknowledgment queue saturated");
}
#endif
/* Reverse UART is a separate wire; sender TX task is never a UART reader. */
static void backchannel_receive_task(void *arg)
{
    (void)arg;
    enum { SYNC0, SYNC1, TYPE, SEQ, LEN, PAYLOAD, CRC } state = SYNC0;
    uint8_t type = 0, seq = 0, len = 0, used = 0;
    uint8_t payload[LINK_PAYLOAD_MAX];
    for (;;) {
        uint8_t byte = 0;
        if (uart_read_bytes(CONFIG_APP_LINK_UART_PORT, &byte, 1,
                            pdMS_TO_TICKS(100)) != 1) continue;
        switch (state) {
        case SYNC0: state = byte == LINK_SYNC0 ? SYNC1 : SYNC0; break;
        case SYNC1: state = byte == LINK_SYNC1 ? TYPE :
                              byte == LINK_SYNC0 ? SYNC1 : SYNC0; break;
        case TYPE: type = byte; state = SEQ; break;
        case SEQ: seq = byte; state = LEN; break;
        case LEN:
            len = byte;
            used = 0;
            state = len > LINK_PAYLOAD_MAX ? SYNC0 : len ? PAYLOAD : CRC;
            break;
        case PAYLOAD:
            payload[used++] = byte;
            if (used == len) state = CRC;
            break;
        case CRC: {
            uint8_t check[LINK_PAYLOAD_MAX + 3] = {type, seq, len};
            memcpy(&check[3], payload, len);
            if (crc8(check, (size_t)len + 3) == byte) {
                if (type == LINK_TYPE_MGMT_REPLY) {
                    link_mgmt_reply_t response;
                    if (link_mgmt_decode_reply(payload, len, &response) &&
                        response.id == s_pending_mgmt_id) {
                        s_management_responses++;
                        s_peer_capabilities = response.capabilities;
                        ESP_LOGI(TAG, "pad capabilities 0x%02x, reply %" PRIu32,
                                 response.capabilities, s_management_responses);
                    }
#if CONFIG_APP_USB_PROXY
                } else if (type == LINK_PROXY_TYPE_ACK && len == 2) {
                    s_proxy_ack_token = payload[0];
                    s_proxy_ack_code = payload[1];
                    s_proxy_ack_pending = true;
#endif
#if CONFIG_APP_OTA_LINK_RX
                } else if (type == LINK_TYPE_OTA_CTRL ||
                           type == LINK_TYPE_OTA_DATA) {
                    input_ota_process_frame(type, payload, len);
#endif
#if CONFIG_APP_USB_PROXY && CONFIG_APP_USB_HID_HOST
                } else if (type == LINK_TYPE_PROXY_SET_REPORT) {
                    proxy_set_report_frame(payload, len);
                } else if (type == LINK_TYPE_PROXY_GET_REQUEST && len == 6) {
                    (void)usb_hid_host_request_proxy_get_report(
                        payload[0], payload[1], payload[2],
                        payload[3], payload[4], payload[5]);
#endif
#if CONFIG_APP_USB_HID_HOST
                } else if (type == LINK_TYPE_KEYBOARD_LEDS && len == 1) {
                    usb_hid_host_request_keyboard_leds(payload[0] & 0x1fu);
#endif
                }
            }
            state = SYNC0;
            break;
        }
        }
    }
}
#endif
#endif /* CONFIG_APP_LINK_SENDER */

/* ---------------------------------------------------------------------- receiver */

#if CONFIG_APP_LINK_RECEIVER

static volatile uint32_t s_last_frame_tick;
static uint32_t s_rx_frames;
static volatile uint32_t s_peer_timeout_events;
#if !CONFIG_APP_LINK_PROBE_RX
static uint32_t s_crc_errors; /* only the real receive path counts these */
static uint32_t s_seq_gap_events;
static bool s_have_rx_seq;
static uint8_t s_expected_rx_seq;
#endif

#if CONFIG_APP_USB_PROXY
static link_proxy_rx_t s_proxy_rx;
static struct {
    uint8_t address, iface, token, length, position;
    uint8_t data[64];
} s_proxy_raw;
#endif

#if CONFIG_APP_OTA_RELAY
/* Called by the BLE OTA service; reverse queue implementation follows below. */
static bool reverse_enqueue(uint8_t type, const uint8_t *payload, uint8_t len);
static SemaphoreHandle_t s_ota_reply_sem;
static SemaphoreHandle_t s_ota_request_mutex;
static volatile uint8_t s_ota_wait_token, s_ota_response_token;
static volatile uint8_t s_ota_response_code;
static uint8_t s_ota_reply_status[20] = {1};
static uint8_t s_ota_next_token;
bool chip_link_remote_ota_status(uint8_t out[20])
{
    if (!out) return false;
    if (!s_ota_request_mutex ||
        xSemaphoreTake(s_ota_request_mutex, pdMS_TO_TICKS(250)) != pdTRUE)
        return false;
    memcpy(out, s_ota_reply_status, 20);
    xSemaphoreGive(s_ota_request_mutex);
    return true;
}
static bool remote_ota_request(uint8_t type, const uint8_t *payload, uint8_t len)
{
    if (!payload || !s_ota_request_mutex || !s_ota_reply_sem ||
        len == 0 || len >= LINK_PAYLOAD_MAX ||
        xSemaphoreTake(s_ota_request_mutex, pdMS_TO_TICKS(6000)) != pdTRUE)
        return false;
    uint8_t request[LINK_PAYLOAD_MAX] = {++s_ota_next_token};
    memcpy(request + 1, payload, len);
    s_ota_wait_token = request[0];
    s_ota_response_token = 0;
    while (xSemaphoreTake(s_ota_reply_sem, 0) == pdTRUE) {}
    bool accepted = false;
    /* A lost acknowledgment must not make a valid flash write fail. Retry
     * the SAME token and bytes; the input board deduplicates it before
     * calling esp_ota_write or mutating the OTA state machine. */
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        while (xSemaphoreTake(s_ota_reply_sem, 0) == pdTRUE) {}
        if (!reverse_enqueue(type, request, len + 1)) break;
        if (xSemaphoreTake(s_ota_reply_sem, pdMS_TO_TICKS(5000)) == pdTRUE &&
            s_ota_response_token == s_ota_wait_token) {
            accepted = s_ota_response_code == 0;
            break; /* An explicit rejection is not a timeout. */
        }
    }
    xSemaphoreGive(s_ota_request_mutex);
    return accepted;
}
bool chip_link_remote_ota_control(const uint8_t packet[20])
{
    return remote_ota_request(LINK_TYPE_OTA_CTRL, packet, 20);
}
bool chip_link_remote_ota_data(const uint8_t *packet, uint8_t len)
{
    return remote_ota_request(LINK_TYPE_OTA_DATA, packet, len);
}
#endif
static uint8_t s_peer_present;
#if CONFIG_APP_LINK_BACKCHANNEL
/* Single reverse-writer task prevents TinyUSB and UART RX callbacks from
 * interleaving bytes on the bidirectional wire. */
typedef struct {
    uint8_t type;
    uint8_t len;
    uint8_t payload[LINK_PAYLOAD_MAX];
} link_reverse_msg_t;
static QueueHandle_t s_reverse_tx_queue;
static uint8_t s_reverse_tx_sequence;
static bool reverse_enqueue(uint8_t type, const uint8_t *payload, uint8_t len)
{
    if (!s_reverse_tx_queue || len > LINK_PAYLOAD_MAX) return false;
    link_reverse_msg_t msg = {.type = type, .len = len};
    if (len) memcpy(msg.payload, payload, len);
    return xQueueSend(s_reverse_tx_queue, &msg, 0) == pdPASS;
}

#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_RECEIVER
bool chip_link_proxy_send_get_report(uint8_t token, uint8_t address, uint8_t iface,
                                    uint8_t report_type, uint8_t id, uint8_t max_length)
{
    if (report_type != 2 && report_type != 3) return false;
    if (!max_length || max_length > 64) return false;
    const uint8_t request[6] = {token, address, iface, report_type, id, max_length};
    return reverse_enqueue(LINK_TYPE_PROXY_GET_REQUEST, request, sizeof(request));
}
static uint8_t s_reverse_proxy_serial;
static uint32_t s_proxy_controls_dropped;
bool chip_link_proxy_send_set_report(uint8_t address, uint8_t iface,
                                    uint8_t report_type, uint8_t report_id,
                                    const uint8_t *payload, uint16_t len)
{
    if (!s_reverse_tx_queue || !payload || !len || len > 64 ||
        (report_type != 2 && report_type != 3)) return false;
    const uint8_t token = ++s_reverse_proxy_serial;
    /* One or two adjacent frames. All fragments have identity, length,
     * token and offset; missing fragments are rejected on the input chip. */
    const uint8_t count = (uint8_t)((len + 55) / 56);
    if (uxQueueSpacesAvailable(s_reverse_tx_queue) < count) {
        ++s_proxy_controls_dropped;
        return false;
    }
    for (uint8_t off = 0; off < len;) {
        const uint8_t n = len - off > 56 ? 56 : (uint8_t)(len - off);
        uint8_t bytes[LINK_PAYLOAD_MAX] = {
            address, iface, token, report_type, report_id,
            (uint8_t)len, off, n
        };
        memcpy(bytes + 8, payload + off, n);
        if (!reverse_enqueue(LINK_TYPE_PROXY_SET_REPORT, bytes, n + 8)) {
            ++s_proxy_controls_dropped;
            return false;
        }
        off += n;
    }
    return true;
}
#endif
static void management_send_reply(const uint8_t *payload, uint8_t len)
{
    if (!reverse_enqueue(LINK_TYPE_MGMT_REPLY, payload, len))
        ESP_LOGW(TAG, "management reply queue overflow");
}
void chip_link_send_keyboard_leds(uint8_t leds)
{
    const uint8_t value = leds & 0x1fu;
    if (!reverse_enqueue(LINK_TYPE_KEYBOARD_LEDS, &value, 1))
        ESP_LOGW(TAG, "keyboard LED link queue overflow");
}
static void reverse_sender_task(void *arg)
{
    (void)arg;
    link_reverse_msg_t msg;
    for (;;) {
        if (xQueueReceive(s_reverse_tx_queue, &msg, portMAX_DELAY) != pdTRUE)
            continue;
        uint8_t packet[LINK_FRAME_MAX] = {
            LINK_SYNC0, LINK_SYNC1, msg.type, s_reverse_tx_sequence++, msg.len
        };
        memcpy(&packet[5], msg.payload, msg.len);
        packet[5 + msg.len] = crc8(&packet[2], (size_t)msg.len + 3);
        const int n = (int)msg.len + 6;
        if (uart_write_bytes(CONFIG_APP_LINK_UART_PORT,
                             (const char *)packet, n) != n)
            ESP_LOGW(TAG, "reverse UART frame write failed");
    }
}
#endif
static host_diag_wire_t s_host_diag;
static bool s_host_diag_seen;
static uint32_t s_host_diag_tick;
static portMUX_TYPE s_host_diag_mux = portMUX_INITIALIZER_UNLOCKED;

/*
 * Where a received report goes depends on which bridge this is:
 *   - BLE split: into ble_hid_host's accumulator, next to its local keyboard.
 *   - USB split: into the shared accumulator, which is the only producer there.
 * Wrapped in macros so the frame handler below reads the same in both.
 */
#if CONFIG_APP_ENABLE_HID_HOST
#define LINK_ACCUM_MOUSE(b, dx, dy, w) ble_hid_host_inject_mouse((b), (dx), (dy), (w))
#define LINK_MOUSE_PRESENT(on)         ble_hid_host_set_remote_mouse((on))
#define LINK_SET_KEYBOARD(m, k)        ((void)0) /* keyboard is local on that chip */
#define LINK_KEYBOARD_PRESENT(on)      ((void)(on))
#define LINK_SET_CONSUMER(u)           ((void)(u))
#else
#define LINK_ACCUM_MOUSE(b, dx, dy, w) input_state_accum_mouse((b), (dx), (dy), (w))
#define LINK_MOUSE_PRESENT(on)         input_state_set_mouse_present((on))
#define LINK_SET_KEYBOARD(m, k)        input_state_set_keyboard((m), (k))
#define LINK_KEYBOARD_PRESENT(on)      input_state_set_keyboard_present((on))
#define LINK_SET_CONSUMER(u)           input_state_set_consumer((u))
#endif

/*
 * The mode frame only means anything on a chip that owns a USB pad, because switching identity
 * is what it asks for. Everywhere else it is accepted and discarded, so an input chip built with
 * passthrough enabled can talk to a pad chip built without it.
 */
#if CONFIG_APP_USB_PASSTHROUGH && CONFIG_APP_USB_PAD
#include "usb_pad.h"
#define LINK_SET_MODE(pt) usb_pad_request_mode((pt))
#else
#define LINK_SET_MODE(pt) ((void)(pt))
#endif

bool chip_link_peer_alive(void)
{
    const uint32_t last = s_last_frame_tick;
    const uint32_t now = (uint32_t)xTaskGetTickCount();
    const uint32_t timeout = (uint32_t)pdMS_TO_TICKS(CONFIG_APP_LINK_PEER_TIMEOUT_MS);
    return link_peer_recent(last, now, timeout);
}

static void mark_valid_frame(uint8_t seq)
{
#if !CONFIG_APP_LINK_PROBE_RX
    if (s_have_rx_seq && seq != s_expected_rx_seq) {
        s_seq_gap_events++;
#if CONFIG_APP_USB_PROXY && CONFIG_APP_USB_PAD
        /* A missing sequenced UART frame may be a key/button release. */
        if (usb_pad_proxy_active()) usb_pad_proxy_request(false);
#endif
    }
    s_have_rx_seq = true;
    s_expected_rx_seq = (uint8_t)(seq + 1);
#else
    (void)seq;
#endif
    s_last_frame_tick = (uint32_t)xTaskGetTickCount();
    s_rx_frames++;
}

static void handle_frame(uint8_t seq, uint8_t type, const uint8_t *p, uint8_t len)
{
    switch (type) {
    case LINK_TYPE_MOUSE:
        if (len != 6) {
            return;
        }
        mark_valid_frame(seq);
        {
            int16_t dx = (int16_t)((uint16_t)p[1] | ((uint16_t)p[2] << 8));
            int16_t dy = (int16_t)((uint16_t)p[3] | ((uint16_t)p[4] << 8));
            int8_t wheel = (int8_t)p[5];
            LINK_ACCUM_MOUSE(p[0], dx, dy, wheel);
        }
        break;

    case LINK_TYPE_KEYBOARD:
        if (len != 7) {
            return;
        }
        mark_valid_frame(seq);
        LINK_SET_KEYBOARD(p[0], &p[1]);
        break;

#if CONFIG_APP_LINK_BACKCHANNEL
    case LINK_TYPE_MGMT_REQUEST: {
        link_mgmt_request_t request;
        if (!link_mgmt_decode_request(p, len, &request)) return;
        mark_valid_frame(seq);
        uint8_t caps = 0;
#if CONFIG_APP_USB_PAD
        caps |= LINK_MGMT_CAP_XINPUT;
#endif
#if CONFIG_APP_USB_PASSTHROUGH
        caps |= LINK_MGMT_CAP_NATIVE_HID;
#endif
#if CONFIG_APP_BLE_CONFIG
        caps |= LINK_MGMT_CAP_BLE_CONFIG;
#endif
#if CONFIG_APP_NATIVE_MOVEMENT_ACTIONS
        caps |= LINK_MGMT_CAP_ACTIONS;
#endif
        uint8_t response[LINK_MGMT_REPLY_LEN];
        link_mgmt_encode_reply(&request, caps, response);
        management_send_reply(response, sizeof(response));
        break;
    }
#endif


#if CONFIG_APP_USB_PROXY
    case LINK_PROXY_TYPE_BEGIN:
    case LINK_PROXY_TYPE_DATA:
    case LINK_PROXY_TYPE_END: {
        mark_valid_frame(seq);
        uint8_t ack[2] = {0};
        const link_proxy_result_t result =
            link_proxy_rx_feed(&s_proxy_rx, type, p, len, ack);
        if (type == LINK_PROXY_TYPE_END) {
            if (result == LINK_PROXY_READY) {
                if (s_proxy_rx.kind == LINK_PROXY_KIND_DESCRIPTOR &&
                    s_proxy_rx.length > 2) {
                    if (!usb_pad_proxy_descriptor_received(
                            s_proxy_rx.slot, s_proxy_rx.data[0], s_proxy_rx.data[1],
                            s_proxy_rx.data + 2, s_proxy_rx.length - 2))
                        ack[1] = LINK_PROXY_ACK_INVALID;
                } else if (s_proxy_rx.kind == LINK_PROXY_KIND_DETACH &&
                           s_proxy_rx.length == 2) {
                    usb_pad_proxy_detached(s_proxy_rx.slot, s_proxy_rx.data[0],
                                            s_proxy_rx.data[1]);
                } else if (s_proxy_rx.kind == LINK_PROXY_KIND_IDENTITY &&
                           s_proxy_rx.length > 2) {
                    if (!usb_pad_proxy_identity_received(
                            s_proxy_rx.slot, s_proxy_rx.data[0], s_proxy_rx.data[1],
                            s_proxy_rx.data + 2, s_proxy_rx.length - 2))
                        ack[1] = LINK_PROXY_ACK_INVALID;
                } else ack[1] = LINK_PROXY_ACK_INVALID;
            }
            if (!reverse_enqueue(LINK_PROXY_TYPE_ACK, ack, sizeof(ack)))
                ESP_LOGW(TAG, "proxy snapshot ACK queue overflow");
        }
        break;
    }
    case LINK_TYPE_PROXY_FAULT:
        if (len != 1 || p[0] != 1) return;
        mark_valid_frame(seq);
        /* A dropped source key-up would leave the PC believing a key is held. */
        usb_pad_proxy_request(false);
        break;
    case LINK_TYPE_PROXY_GET_REPLY: {
        if (len < 5 || p[4] != len - 5 || p[2] > 64 ||
            (unsigned)p[3] + p[4] > p[2]) return;
        mark_valid_frame(seq);
        usb_pad_proxy_get_report_reply(p, len);
        break;
    }
    case LINK_TYPE_PROXY_RAW: {
        if (len < 7 || p[5] != len - 6 || p[3] > sizeof(s_proxy_raw.data) ||
            (unsigned)p[4] + p[5] > p[3]) return;
        mark_valid_frame(seq);
        if (!p[4]) {
            s_proxy_raw.address = p[0];
            s_proxy_raw.iface = p[1];
            s_proxy_raw.token = p[2];
            s_proxy_raw.length = p[3];
            s_proxy_raw.position = 0;
        }
        if (p[0] != s_proxy_raw.address || p[1] != s_proxy_raw.iface ||
            p[2] != s_proxy_raw.token || p[4] != s_proxy_raw.position)
            return;
        memcpy(s_proxy_raw.data + p[4], p + 6, p[5]);
        s_proxy_raw.position += p[5];
        if (s_proxy_raw.position == s_proxy_raw.length) {
            (void)usb_pad_proxy_raw_input(s_proxy_raw.address, s_proxy_raw.iface,
                                           s_proxy_raw.data, s_proxy_raw.length);
            s_proxy_raw.length = s_proxy_raw.position = 0;
        }
        break;
    }
#endif
#if CONFIG_APP_OTA_RELAY
    case LINK_TYPE_OTA_ACK:
        if (len != 22 || !s_ota_reply_sem) return;
        mark_valid_frame(seq);
        if (p[0] == s_ota_wait_token) {
            s_ota_response_token = p[0];
            s_ota_response_code = p[1];
            memcpy(s_ota_reply_status, p + 2, 20);
            xSemaphoreGive(s_ota_reply_sem);
        }
        break;
#endif
    case LINK_TYPE_HOST_STATS:
        if (len != 8) return;
        mark_valid_frame(seq);
        taskENTER_CRITICAL(&s_host_diag_mux);
        s_host_diag = host_diag_decode(p);
        s_host_diag_tick = (uint32_t)xTaskGetTickCount();
        s_host_diag_seen = true;
        taskEXIT_CRITICAL(&s_host_diag_mux);
        break;

    case LINK_TYPE_CONSUMER:
        if (len != 2) return;
        mark_valid_frame(seq);
        LINK_SET_CONSUMER((uint16_t)p[0] | ((uint16_t)p[1] << 8));
        break;

    case LINK_TYPE_MODE:
        if (len != 1) {
            return;
        }
        mark_valid_frame(seq);
        LINK_SET_MODE(p[0] != 0);
        break;

    case LINK_TYPE_KEEPALIVE:
        if (len != 1) {
            return;
        }
        mark_valid_frame(seq);
        if (p[0] != s_peer_present) {
            const uint8_t was = s_peer_present;
            s_peer_present = p[0];
            ESP_LOGI(TAG, "peer serves:%s%s",
                     (s_peer_present & LINK_PRESENT_MOUSE) ? " mouse" : "",
                     (s_peer_present & LINK_PRESENT_KEYBOARD) ? " keyboard" : "");
            /* A class that went away sends no more reports, so drop what it was holding -
             * otherwise a button or key held at that instant stays held forever. */
            if ((was & LINK_PRESENT_MOUSE) && !(s_peer_present & LINK_PRESENT_MOUSE)) {
                LINK_MOUSE_PRESENT(false);
            }
            if ((was & LINK_PRESENT_KEYBOARD) && !(s_peer_present & LINK_PRESENT_KEYBOARD)) {
                LINK_KEYBOARD_PRESENT(false);
            }
        }
        break;

    default:
        break;
    }
}

static void receiver_task(void *arg)
{
    (void)arg;
#if CONFIG_APP_LINK_PROBE_RX
    /*
     * Pin sweep. The wiring between the two SoCs on this board is not documented in the
     * places we looked (the ESP-IDF ot_br example hardcodes GPIO4/5, but its README shows
     * that as DevKit-to-DevKit wiring), so instead of guessing we listen.
     *
     * GPIO19/20 are the S3's USB pins and carry our console; 26..37 are flash and PSRAM.
     * Neither appears below. Everything here is configured as an input only.
     */
    static const int candidates[] = {4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                     16, 17, 18, 21, 38, 39, 40, 41, 42, 43, 44, 45,
                                     46, 47, 48, 1,  2,  3};
    ESP_LOGW(TAG, "RX PIN SWEEP: %d candidates, ~1 s each - the peer keepalives every %d ms",
             (int)(sizeof(candidates) / sizeof(candidates[0])), LINK_KEEPALIVE_MS);

    for (;;) {
        int best_pin = -1;
        uint32_t best_bytes = 0;
        for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
            const int pin = candidates[i];
            if (uart_set_pin(CONFIG_APP_LINK_UART_PORT, CONFIG_APP_LINK_TX_GPIO, pin,
                             UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
                continue;
            }
            uart_flush_input(CONFIG_APP_LINK_UART_PORT);

            uint32_t bytes = 0, frames = 0, syncs = 0;
            int64_t until = esp_timer_get_time() + 1000 * 1000;
            uint8_t prev = 0;
            while (esp_timer_get_time() < until) {
                uint8_t b;
                if (uart_read_bytes(CONFIG_APP_LINK_UART_PORT, &b, 1, pdMS_TO_TICKS(20)) == 1) {
                    bytes++;
                    if (prev == LINK_SYNC0 && b == LINK_SYNC1) {
                        syncs++;
                        /* Read the rest of the frame and check the CRC, so that a random
                         * 0xA5 0x5A in noise cannot be mistaken for our peer. */
                        uint8_t hdr[3]; /* type, sequence, length */
                        if (uart_read_bytes(CONFIG_APP_LINK_UART_PORT, hdr, 3,
                                            pdMS_TO_TICKS(20)) == 3 &&
                            hdr[2] <= LINK_PAYLOAD_MAX) {
                            uint8_t body[LINK_PAYLOAD_MAX + 1];
                            int need = hdr[2] + 1;
                            if (uart_read_bytes(CONFIG_APP_LINK_UART_PORT, body, need,
                                                pdMS_TO_TICKS(20)) == need) {
                                uint8_t chk[LINK_PAYLOAD_MAX + 3];
                                chk[0] = hdr[0];
                                chk[1] = hdr[1];
                                chk[2] = hdr[2];
                                memcpy(&chk[3], body, hdr[2]);
                                if (crc8(chk, (size_t)hdr[2] + 3) == body[hdr[2]]) {
                                    frames++;
                                }
                            }
                        }
                    }
                    prev = b;
                }
            }

            if (bytes) {
                ESP_LOGW(TAG, "  GPIO%-2d: %" PRIu32 " bytes, %" PRIu32 " syncs, %" PRIu32
                              " VALID FRAMES%s",
                         pin, bytes, syncs, frames, frames ? "   <<< THIS IS THE PIN" : "");
            }
            if (bytes > best_bytes) {
                best_bytes = bytes;
                best_pin = pin;
            }
        }
        if (best_pin < 0) {
            ESP_LOGE(TAG, "sweep found nothing - is the peer sending, and is TX=GPIO%d right?",
                     CONFIG_APP_LINK_TX_GPIO);
        } else {
            ESP_LOGW(TAG, "sweep done, most traffic on GPIO%d (%" PRIu32 " bytes)", best_pin,
                     best_bytes);
        }
    }
#else
    /* Byte-wise state machine. Deliberately not uart_read_bytes() into a big buffer with
     * memchr for the sync word: at 66 frames/s the cost is irrelevant, and resynchronising
     * mid-stream after boot chatter is much easier to get right one byte at a time. */
    enum { WAIT_S0, WAIT_S1, WAIT_TYPE, WAIT_SEQ, WAIT_LEN, WAIT_PAYLOAD, WAIT_CRC } state = WAIT_S0;
    uint8_t type = 0, seq = 0, len = 0, got = 0;
    uint8_t payload[LINK_PAYLOAD_MAX];
    bool peer_was_alive = false;
    int64_t last_stat_us = esp_timer_get_time();
    uint32_t stat_frames = 0;

    for (;;) {
        uint8_t b;
        int n = uart_read_bytes(CONFIG_APP_LINK_UART_PORT, &b, 1, pdMS_TO_TICKS(100));
        if (n == 1) {
            switch (state) {
            case WAIT_S0:
                state = (b == LINK_SYNC0) ? WAIT_S1 : WAIT_S0;
                break;
            case WAIT_S1:
                /* A second 0xA5 could be the start of a real frame, so stay armed. */
                state = (b == LINK_SYNC1) ? WAIT_TYPE : (b == LINK_SYNC0 ? WAIT_S1 : WAIT_S0);
                break;
            case WAIT_TYPE:
                type = b;
                state = WAIT_SEQ;
                break;
            case WAIT_SEQ:
                seq = b;
                state = WAIT_LEN;
                break;
            case WAIT_LEN:
                len = b;
                if (len > LINK_PAYLOAD_MAX) {
                    state = WAIT_S0; /* not ours - resynchronise */
                    break;
                }
                got = 0;
                state = len ? WAIT_PAYLOAD : WAIT_CRC;
                break;
            case WAIT_PAYLOAD:
                payload[got++] = b;
                if (got == len) {
                    state = WAIT_CRC;
                }
                break;
            case WAIT_CRC: {
                uint8_t check[LINK_PAYLOAD_MAX + 3];
                check[0] = type;
                check[1] = seq;
                check[2] = len;
                memcpy(&check[3], payload, len);
                if (crc8(check, (size_t)len + 3) == b) {
                    handle_frame(seq, type, payload, len);
                } else {
                    s_crc_errors++;
#if CONFIG_APP_USB_PROXY && CONFIG_APP_USB_PAD
                    /* Corrupted raw reports cannot be safely replayed later. */
                    if (usb_pad_proxy_active()) usb_pad_proxy_request(false);
#endif
                }
                state = WAIT_S0;
                break;
            }
            }
        }

        /* Link watchdog: silence is meaningful, because the sender keepalives. */
        bool alive = chip_link_peer_alive();
        if (peer_was_alive && !alive) {
            s_peer_timeout_events++;
            ESP_LOGW(TAG, "peer silent for %d ms - clearing its input state",
                     CONFIG_APP_LINK_PEER_TIMEOUT_MS);
            LINK_MOUSE_PRESENT(false);
            LINK_KEYBOARD_PRESENT(false);
            s_peer_present = 0;
        } else if (!peer_was_alive && alive) {
            ESP_LOGI(TAG, "peer link up");
        }
        peer_was_alive = alive;

        int64_t now = esp_timer_get_time();
        if (now - last_stat_us >= 10 * 1000 * 1000) {
            if (s_rx_frames != stat_frames) {
                ESP_LOGI(TAG, "received %" PRIu32 " frames (CRC errors %" PRIu32
                              ", sequence-gap events %" PRIu32 ")",
                         s_rx_frames, s_crc_errors, s_seq_gap_events);
                stat_frames = s_rx_frames;
            }
            last_stat_us = now;
        }
    }
#endif /* CONFIG_APP_LINK_PROBE_RX */
}

#endif /* CONFIG_APP_LINK_RECEIVER */

/* ---------------------------------------------------------------- diagnostics */

/* Aligned ESP32 32-bit counter reads are atomic; a snapshot is best-effort, read-only. */
void chip_link_get_host_stats(chip_link_host_stats_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
#if CONFIG_APP_LINK_RECEIVER
    host_diag_wire_t snapshot;
    uint32_t tick;
    bool seen;
    taskENTER_CRITICAL(&s_host_diag_mux);
    snapshot = s_host_diag;
    tick = s_host_diag_tick;
    seen = s_host_diag_seen;
    taskEXIT_CRITICAL(&s_host_diag_mux);

    const uint32_t age_ticks = (uint32_t)xTaskGetTickCount() - tick;
    const uint32_t age_ms = age_ticks >= 65535u / portTICK_PERIOD_MS
                            ? 65535u : age_ticks * portTICK_PERIOD_MS;
    out->age_ms = (uint16_t)age_ms;
    out->available = seen && chip_link_peer_alive() && age_ms <= 3000u;
    out->interfaces = snapshot.interfaces;
    out->reports = snapshot.reports;
    out->unhandled = snapshot.unhandled;
    out->transfer_errors = snapshot.transfer_errors;
#endif
}

void chip_link_get_stats(chip_link_stats_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
#if CONFIG_APP_LINK_RECEIVER
    out->received_frames = s_rx_frames;
    out->timeout_events = s_peer_timeout_events;
#if !CONFIG_APP_LINK_PROBE_RX
    out->crc_errors = s_crc_errors;
    out->sequence_gaps = s_seq_gap_events;
#endif
    out->peer_alive = chip_link_peer_alive();
#endif
}

/* -------------------------------------------------------------------------- start */

esp_err_t chip_link_start(void)
{
#if CONFIG_APP_LINK_DISABLED
    return ESP_OK;
#else
#if CONFIG_APP_LINK_BACKCHANNEL
    if (CONFIG_APP_LINK_TX_GPIO < 0 || CONFIG_APP_LINK_RX_GPIO < 0) {
        ESP_LOGE(TAG, "bidirectional link requires physical TX and RX pins on both chips");
        return ESP_ERR_INVALID_ARG;
    }
#endif
    esp_err_t err = link_uart_init();
    if (err != ESP_OK) {
        return err;
    }

#if CONFIG_APP_LINK_SENDER
    s_tx_queue = xQueueCreate(16, sizeof(link_evt_t));
    if (!s_tx_queue) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(sender_task, "link_tx", 3072, NULL, 6, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "mode: sender (mouse -> host chip)");
#if CONFIG_APP_LINK_BACKCHANNEL
    if (xTaskCreate(backchannel_receive_task, "link_mgmt_rx", 3072, NULL, 5, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
#endif
#endif

#if CONFIG_APP_LINK_RECEIVER
#if CONFIG_APP_LINK_BACKCHANNEL
    s_reverse_tx_queue = xQueueCreate(8, sizeof(link_reverse_msg_t));
#if CONFIG_APP_OTA_RELAY
    s_ota_reply_sem = xSemaphoreCreateBinary();
    s_ota_request_mutex = xSemaphoreCreateMutex();
    if (!s_ota_reply_sem || !s_ota_request_mutex) return ESP_ERR_NO_MEM;
#endif
    if (!s_reverse_tx_queue ||
        xTaskCreate(reverse_sender_task, "link_reverse_tx", 3072,
                    NULL, 5, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
#endif
    /* Priority above the mapper so an arriving frame is parsed before the next pad tick
     * consumes the state - that is the whole point of the split. */
    if (xTaskCreate(receiver_task, "link_rx", 3072, NULL, 6, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "mode: receiver (mouse arrives over UART)");
#endif

    return ESP_OK;
#endif
}
