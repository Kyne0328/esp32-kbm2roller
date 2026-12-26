/* USB gamepad: GameSir Cyclone 2 wired XInput identity with its auxiliary HID interface. */

#include "usb_pad.h"
#include "xinput_report.h"
#include "gamepad_axis.h"
#include "input_accumulator.h"
#include "hid_mouse_report.h"
#include "hid_transition_queue.h"
#include "input_trace.h"
#include "chip_link.h"
#if CONFIG_APP_USB_PROXY
#include "link_proxy_get.h"
#include "usb_identity.h"
#endif

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_APP_USB_PROXY
#include "freertos/semphr.h"
#endif
#include "sdkconfig.h"

#include "tinyusb.h"
#include "device/usbd.h"
#include "device/usbd_pvt.h"

static const char *TAG = "usb_pad";
static volatile uint32_t s_usb_reports_queued;
static volatile uint32_t s_usb_reports_busy;
static volatile uint32_t s_usb_reports_completed;
static volatile uint32_t s_usb_reports_failed;
static volatile uint32_t s_usb_last_completion_us;
static volatile uint32_t s_usb_completion_interval_us;
static volatile uint32_t s_usb_completion_max_us;

/* USB transfer completion is not the same as TinyUSB enqueue, and is not
 * proof that the host application processed the report. */
static void usb_report_completion(bool success)
{
    if (!success) {
        __atomic_add_fetch(&s_usb_reports_failed, 1, __ATOMIC_RELAXED);
        return;
    }
    const uint32_t now = (uint32_t)esp_timer_get_time();
    const uint32_t previous = __atomic_exchange_n(
        &s_usb_last_completion_us, now, __ATOMIC_RELAXED);
    if (previous) {
        const uint32_t dt = now - previous;
        __atomic_store_n(&s_usb_completion_interval_us, dt, __ATOMIC_RELAXED);
        uint32_t max = __atomic_load_n(&s_usb_completion_max_us, __ATOMIC_RELAXED);
        while (dt > max &&
               !__atomic_compare_exchange_n(&s_usb_completion_max_us, &max, dt,
                                             false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    }
    __atomic_add_fetch(&s_usb_reports_completed, 1, __ATOMIC_RELAXED);
}

void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report, uint16_t len)
{
    (void)instance; (void)report; (void)len;
    usb_report_completion(true);
}

void tud_hid_report_failed_cb(uint8_t instance, hid_report_type_t report_type,
                              uint8_t const *report, uint16_t transferred)
{
    (void)instance; (void)report_type; (void)report; (void)transferred;
    usb_report_completion(false);
}

/* ------------------------------------------------------------------ descriptors */

/*
 * Default USB identity: GameSir Cyclone 2 wired XInput mode, captured from the
 * owner's 3537:1053 / bcdDevice 0x0352 controller. The device is a composite:
 *
 *   interface 0  FF/5D/01 XUSB, EP 0x82 IN (1 ms), EP 0x02 OUT (8 ms)
 *   interface 1  HID 1.10, EP 0x84 IN (1 ms), EP 0x04 OUT (5 ms)
 *
 * The configuration descriptor below is the captured 80-byte layout. The 214-byte
 * HID report descriptor is the public GameSir descriptor independently documented
 * for Cyclone 2 3537:1053; it exposes keyboard/consumer/mouse collections plus the
 * vendor 0xFFF0 channel with report IDs 0x0F, 0x10 and 0x12.
 */
#define XINPUT_EP_IN       0x82
#define XINPUT_EP_OUT      0x02
#define XINPUT_EP_SIZE     32
#define XINPUT_IN_REPORT_LEN XINPUT_WIRE_REPORT_LEN

#define CYCLONE_HID_EP_IN       0x84
#define CYCLONE_HID_EP_OUT      0x04
#define CYCLONE_HID_EP_SIZE     64
#define CYCLONE_HID_REPORT_SIZE 64
#define CYCLONE_HID_PAYLOAD_LEN 63
#define CYCLONE_REPORT_RESPONSE 0x10
#define CYCLONE_REPORT_STATE    0x12
#define CYCLONE_REPORT_COMMAND  0x0F
#define CYCLONE_STREAM_TIMEOUT_US 2000000LL

#if CFG_TUD_HID_EP_BUFSIZE < CYCLONE_HID_REPORT_SIZE
#error "Cyclone 2 auxiliary HID requires a 64-byte TinyUSB HID endpoint buffer"
#endif

static const tusb_desc_device_t s_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = 0x40,
    .idVendor = 0x3537,
    .idProduct = 0x1053,
    .bcdDevice = 0x0352,
    .iManufacturer = 0x00,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

#define XINPUT_CONFIG_TOTAL_LEN 80

static const uint8_t s_config_desc[] = {
    /* Configuration: 80 B, 2 interfaces, bus-powered, 500 mA. */
    0x09, TUSB_DESC_CONFIGURATION, 0x50, 0x00,
    0x02, 0x01, 0x00, 0x80, 0xFA,

    /* Interface 0: XUSB. */
    0x09, TUSB_DESC_INTERFACE,
    0x00, 0x00, 0x02, 0xFF, 0x5D, 0x01, 0x00,

    /* Cyclone 2 vendor descriptor 0x21, captured byte-for-byte. */
    0x10, 0x21, 0x10, 0x01, 0x01, 0x24, 0x82, 0x14,
    0x03, 0x00, 0x03, 0x13, 0x02, 0x00, 0x03, 0x00,

    /* XInput IN/OUT. */
    0x07, TUSB_DESC_ENDPOINT, XINPUT_EP_IN, TUSB_XFER_INTERRUPT,
    0x20, 0x00, CONFIG_APP_XINPUT_EP_INTERVAL_MS,
    0x07, TUSB_DESC_ENDPOINT, XINPUT_EP_OUT, TUSB_XFER_INTERRUPT,
    0x20, 0x00, 0x08,

    /* Interface 1: auxiliary HID. */
    0x09, TUSB_DESC_INTERFACE,
    0x01, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00,

    /* HID 1.10, one 214-byte report descriptor. */
    0x09, 0x21,
    0x10, 0x01, 0x00, 0x01, 0x22, 0xD6, 0x00,

    /* Auxiliary HID IN/OUT. */
    0x07, TUSB_DESC_ENDPOINT, CYCLONE_HID_EP_IN, TUSB_XFER_INTERRUPT,
    0x40, 0x00, 0x01,
    0x07, TUSB_DESC_ENDPOINT, CYCLONE_HID_EP_OUT, TUSB_XFER_INTERRUPT,
    0x40, 0x00, 0x05,
};

static const uint8_t s_cyclone_hid_report_desc[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x03, 0x05, 0x07, 0x19, 0xE0,
    0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x01, 0x05, 0x07, 0x19, 0x00, 0x2A, 0xFF,
    0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x0A, 0x81, 0x00,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x03, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03,
    0x91, 0x02, 0x95, 0x05, 0x91, 0x01, 0xC0, 0x06, 0x0C, 0x00, 0x09, 0x01,
    0xA1, 0x01, 0x85, 0x02, 0x19, 0x00, 0x2B, 0xFF, 0xFF, 0x00, 0x00, 0x15,
    0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00, 0x75, 0x10, 0x95, 0x02, 0x81, 0x00,
    0xC0, 0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x09, 0x09, 0x01, 0xA1,
    0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95,
    0x05, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01, 0x05,
    0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75,
    0x10, 0x95, 0x02, 0x81, 0x06, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75,
    0x08, 0x95, 0x01, 0x81, 0x06, 0x95, 0x01, 0x81, 0x03, 0xC0, 0xC0, 0x06,
    0xF0, 0xFF, 0x09, 0x40, 0xA1, 0x01, 0x06, 0x00, 0xFF, 0x09, 0x00, 0x85,
    0x10, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x35, 0x00, 0x46, 0xFF, 0x00, 0x75,
    0x08, 0x95, 0x3F, 0x81, 0x02, 0x85, 0x12, 0x09, 0x21, 0x95, 0x3F, 0x81,
    0x02, 0x85, 0x0F, 0x09, 0x22, 0x95, 0x3F, 0x91, 0x02, 0xC0,
};

_Static_assert(sizeof(s_config_desc) == XINPUT_CONFIG_TOTAL_LEN,
               "Cyclone configuration descriptor must stay 80 bytes");
_Static_assert(sizeof(s_cyclone_hid_report_desc) == 214,
               "Cyclone HID report descriptor must stay 214 bytes");

/*
 * String index 1 intentionally exists only as an array placeholder: the captured
 * device descriptor has iManufacturer = 0, iProduct = 2 and iSerialNumber = 3.
 */
static const char *s_strings[] = {
    (const char[]){0x09, 0x04},
    "",
    "Xbox 360 Controller for Windows",
    "00006F64096B22E7",
};

/* --------------------------------------------------------------- report state */

/* s_report is the DMA/USB transfer buffer. s_last_report tracks only a report that TinyUSB
 * actually accepted for transmission; keeping them separate prevents a failed queue attempt
 * from being mistaken for a successfully delivered state on the next mapper tick. */
static uint8_t s_report[XINPUT_IN_REPORT_LEN];
static uint8_t s_last_report[XINPUT_IN_REPORT_LEN];
static bool s_last_report_valid; /* A newly enumerated host needs the first report, even if unchanged. */
static uint8_t s_out_buf[XINPUT_EP_SIZE];
static bool s_mounted;
static uint8_t s_rumble_left;
static uint8_t s_rumble_right;
static uint8_t s_led_pattern;

static int64_t s_cyclone_stream_until_us;
static uint8_t s_cyclone_response[CYCLONE_HID_PAYLOAD_LEN];
static bool s_cyclone_response_pending;
static uint8_t s_cyclone_profile_id = 1;
#if CONFIG_APP_USB_PASSTHROUGH
/* Native HID report IDs are shared by TinyUSB callbacks and descriptor source. */
#define PT_REPORT_ID_KBD 1
#define PT_REPORT_ID_MOUSE 2
#define PT_REPORT_ID_CONSUMER 3
static bool s_descriptor_passthrough;
#endif

/* --------------------------------------------------- XInput class driver (TinyUSB) */

static void xinput_init(void)
{
    s_last_report_valid = false;
    memset(s_report, 0, sizeof(s_report));
    s_report[0] = 0x00;                   /* message type: control surface data */
    s_report[1] = XINPUT_IN_REPORT_LEN;   /* length, 0x14 */
    s_cyclone_stream_until_us = 0;
    s_cyclone_response_pending = false;
    s_cyclone_profile_id = 1;
}

static bool xinput_deinit(void)
{
    return true;
}

static void xinput_reset(uint8_t rhport)
{
    (void)rhport;
    s_mounted = false;
    s_last_report_valid = false;
    s_rumble_left = 0;
    s_rumble_right = 0;
    s_led_pattern = 0;
    s_cyclone_stream_until_us = 0;
    s_cyclone_response_pending = false;
}

static uint16_t xinput_open(uint8_t rhport, tusb_desc_interface_t const *desc_intf,
                            uint16_t max_len)
{
    /* Claim only our own interface signature, so this driver cannot swallow someone else's. */
    if (desc_intf->bInterfaceClass != 0xFF || desc_intf->bInterfaceSubClass != 0x5D ||
        desc_intf->bInterfaceProtocol != 0x01) {
        return 0;
    }

    /*
     * Consume: interface (9) + Cyclone vendor 0x21 (16) + two endpoints (7 each). The vendor
     * descriptor sits between the interface and the endpoints, so it has to be skipped
     * explicitly - tu_desc_next() walks by bLength, which handles it.
     */
    uint16_t drv_len = sizeof(tusb_desc_interface_t) + 16 +
                       2 * sizeof(tusb_desc_endpoint_t);
    TU_VERIFY(max_len >= drv_len, 0);

    uint8_t const *p = (uint8_t const *)desc_intf;
    p = tu_desc_next(p);   /* past the interface descriptor */
    p = tu_desc_next(p);   /* past the vendor 0x21 descriptor */

    for (int i = 0; i < 2; i++) {
        tusb_desc_endpoint_t const *ep = (tusb_desc_endpoint_t const *)p;
        TU_ASSERT(ep->bDescriptorType == TUSB_DESC_ENDPOINT, 0);
        TU_ASSERT(usbd_edpt_open(rhport, ep), 0);
        p = tu_desc_next(p);
    }

    /* A bus reset or re-enumeration invalidates reports cached for the previous host session. */
    s_last_report_valid = false;
    __atomic_store_n(&s_usb_last_completion_us, 0, __ATOMIC_RELAXED);
    s_mounted = true;

    /* Arm the OUT endpoint so the host can send rumble and LED packets immediately. */
    usbd_edpt_xfer(rhport, XINPUT_EP_OUT, s_out_buf, sizeof(s_out_buf), false);

    ESP_LOGI(TAG, "XInput interface open: IN 0x%02x, OUT 0x%02x", XINPUT_EP_IN,
             XINPUT_EP_OUT);
    return drv_len;
}

static bool xinput_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                   tusb_control_request_t const *request)
{
    (void)rhport;
    (void)request;

    /*
     * The 360 pad answers a vendor control IN request (bRequest 0x01, wValue 0x0100) with a
     * 20-byte blob; the Linux driver calls it "the magic message" and only third-party pads
     * need it. Windows has never been observed to require it, and answering with zeros is
     * indistinguishable from a pad that has nothing to say - so we accept the setup stage
     * and let the stack complete a zero-length reply rather than stalling, which some hosts
     * treat as an error worth retrying.
     */
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    return false; /* not handled -> the stack stalls it, which is what a real pad does for
                   * requests it does not implement */
}

static bool xinput_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result,
                           uint32_t xferred_bytes)
{
    if (ep_addr == XINPUT_EP_IN) {
        usb_report_completion(result == XFER_RESULT_SUCCESS);
        return true;
    }
    if (ep_addr != XINPUT_EP_OUT || result != XFER_RESULT_SUCCESS) {
        return true;
    }

    /*
     * Host -> device packets share the type/length framing of the input report:
     *   0x00 0x08 ... : rumble, index 3 = left (big) motor, index 4 = right (small) motor
     *   0x01 0x03 x   : LED animation id in index 2
     */
    if (xferred_bytes >= 5 && s_out_buf[0] == 0x00 && s_out_buf[1] == 0x08) {
        if (s_rumble_left != s_out_buf[3] || s_rumble_right != s_out_buf[4]) {
            s_rumble_left = s_out_buf[3];
            s_rumble_right = s_out_buf[4];
            ESP_LOGI(TAG, "rumble from host: left=%u right=%u", s_rumble_left,
                     s_rumble_right);
        }
    } else if (xferred_bytes >= 3 && s_out_buf[0] == 0x01 && s_out_buf[1] == 0x03) {
        s_led_pattern = s_out_buf[2];
        ESP_LOGI(TAG, "LED pattern from host: %u", s_led_pattern);
    }

    /* Re-arm; the host keeps this endpoint polled. */
    usbd_edpt_xfer(rhport, XINPUT_EP_OUT, s_out_buf, sizeof(s_out_buf), false);
    return true;
}

static const usbd_class_driver_t s_xinput_driver = {
#if CFG_TUSB_DEBUG >= 2
    .name = "XINPUT",
#endif
    .init = xinput_init,
    .deinit = xinput_deinit,
    .reset = xinput_reset,
    .open = xinput_open,
    .control_xfer_cb = xinput_control_xfer_cb,
    .xfer_cb = xinput_xfer_cb,
    .sof = NULL,
};


static uint8_t cyclone_axis_u8(int16_t value, bool invert)
{
    int32_t v = invert ? -(int32_t)value : (int32_t)value;
    if (v > GAMEPAD_AXIS_MAX) v = GAMEPAD_AXIS_MAX;
    if (v < -GAMEPAD_AXIS_MAX) v = -GAMEPAD_AXIS_MAX;
    return (uint8_t)(((int64_t)(v + GAMEPAD_AXIS_MAX) * 255 + GAMEPAD_AXIS_MAX) /
                     (2 * GAMEPAD_AXIS_MAX));
}

static uint8_t cyclone_hat(uint8_t dpad)
{
    const bool up = (dpad & GAMEPAD_DPAD_UP) != 0;
    const bool right = (dpad & GAMEPAD_DPAD_RIGHT) != 0;
    const bool down = (dpad & GAMEPAD_DPAD_DOWN) != 0;
    const bool left = (dpad & GAMEPAD_DPAD_LEFT) != 0;

    if (up && !down && right && !left) return 1;
    if (!up && down && right && !left) return 3;
    if (!up && down && !right && left) return 5;
    if (up && !down && !right && left) return 7;
    if (up && !down && !right && !left) return 0;
    if (!up && !down && right && !left) return 2;
    if (!up && down && !right && !left) return 4;
    if (!up && !down && !right && left) return 6;
    return 8; /* neutral / contradictory */
}

static void cyclone_buttons(const gamepad_state_t *state, uint8_t out[3])
{
    const uint16_t btn = state->buttons;
    out[0] = cyclone_hat(state->dpad);

    if (btn & (1u << 6)) out[0] |= 0x10; /* X */
    if (btn & (1u << 3)) out[0] |= 0x20; /* A */
    if (btn & (1u << 5)) out[0] |= 0x40; /* B */
    if (btn & (1u << 7)) out[0] |= 0x80; /* Y */

    out[1] = 0;
    if (btn & (1u << 8)) out[1] |= 0x01; /* LB */
    if (btn & (1u << 9)) out[1] |= 0x02; /* RB */
    if (state->lt) out[1] |= 0x04;
    if (state->rt) out[1] |= 0x08;
    if (btn & (1u << 10)) out[1] |= 0x10; /* View */
    if (btn & (1u << 11)) out[1] |= 0x20; /* Menu */
    if (btn & (1u << 4)) out[1] |= 0x40; /* LS */
    if (btn & (1u << 2)) out[1] |= 0x80; /* RS */

    out[2] = 0; /* Home/Share/L4/R4/M are not produced by the mapper. */
}

static void cyclone_queue_response(const uint8_t *data, size_t len)
{
    memset(s_cyclone_response, 0, sizeof(s_cyclone_response));
    if (len > sizeof(s_cyclone_response)) len = sizeof(s_cyclone_response);
    if (data && len) memcpy(s_cyclone_response, data, len);
    s_cyclone_response_pending = true;
}

static void cyclone_handle_command(const uint8_t *payload, size_t len)
{
    if (!payload || len == 0) return;

    switch (payload[0]) {
    case 0xF2: /* heartbeat: enables report 0x12 for ~2 s on the captured wired unit */
        s_cyclone_stream_until_us = esp_timer_get_time() + CYCLONE_STREAM_TIMEOUT_US;
        break;

    case 0x20: /* documented GameSir rumble command: 20 66 55 LL RR */
        if (len >= 5 && payload[1] == 0x66 && payload[2] == 0x55) {
            s_rumble_left = payload[3];
            s_rumble_right = payload[4];
        }
        break;

    case 0x07: { /* Set Profile -> 0x10/0x06 ACK */
        if (len >= 2 && payload[1] >= 1 && payload[1] <= 4) {
            s_cyclone_profile_id = payload[1];
        }
        const uint8_t ack[] = {0x06};
        cyclone_queue_response(ack, sizeof(ack));
        break;
    }

    case 0x0B: { /* Get Profile -> 0x10/0x0C <profile> */
        const uint8_t reply[] = {0x0C, s_cyclone_profile_id};
        cyclone_queue_response(reply, sizeof(reply));
        break;
    }

    case 0x03: { /* Write Register -> documented generic ACK. */
        const uint8_t ack[] = {0x06};
        cyclone_queue_response(ack, sizeof(ack));
        break;
    }

    default:
        /* Register contents and firmware-specific commands are intentionally not invented. */
        break;
    }
}

static void cyclone_build_state_report(const gamepad_state_t *state,
                                       uint8_t payload[CYCLONE_HID_PAYLOAD_LEN])
{
    memset(payload, 0, CYCLONE_HID_PAYLOAD_LEN);

    payload[0] = cyclone_axis_u8(state->lx, false);
    payload[1] = cyclone_axis_u8(state->ly, true);
    payload[2] = cyclone_axis_u8(state->rx, false);
    payload[3] = cyclone_axis_u8(state->ry, true);
    cyclone_buttons(state, &payload[4]);
    payload[7] = state->lt;
    payload[8] = state->rt;

    /* Public Cyclone research identifies this as a 16-bit timestamp in 5.33 us units. */
    const uint16_t sensor_tick =
        (uint16_t)(((uint64_t)esp_timer_get_time() * 3u) / 16u);
    payload[9] = (uint8_t)(sensor_tick & 0xFF);
    payload[10] = (uint8_t)(sensor_tick >> 8);

    /*
     * Bytes 12..23 are IMU values on the real controller. The bridge has no IMU,
     * so they remain neutral rather than fabricating sensor noise.
     *
     * Bytes 53..61 are the raw/unconfigured controls. The bridge has no second
     * remap/deadzone layer, therefore its raw values are the same controls.
     */
    payload[53] = payload[0];
    payload[54] = payload[1];
    payload[55] = payload[2];
    payload[56] = payload[3];
    payload[57] = payload[4];
    payload[58] = payload[5];
    payload[59] = payload[6];
    payload[60] = state->lt;
    payload[61] = state->rt;
}

static void cyclone_hid_service(const gamepad_state_t *state)
{
#if CONFIG_APP_USB_PASSTHROUGH
    if (s_descriptor_passthrough) return;
#endif
    if (!tud_mounted() || !tud_hid_n_ready(0)) return;

    if (s_cyclone_response_pending) {
        if (tud_hid_n_report(0, CYCLONE_REPORT_RESPONSE,
                             s_cyclone_response, sizeof(s_cyclone_response))) {
            s_cyclone_response_pending = false;
        }
        return;
    }

    if (esp_timer_get_time() > s_cyclone_stream_until_us) return;

    uint8_t payload[CYCLONE_HID_PAYLOAD_LEN];
    cyclone_build_state_report(state, payload);
    (void)tud_hid_n_report(0, CYCLONE_REPORT_STATE, payload, sizeof(payload));
}

#if CONFIG_APP_USB_PASSTHROUGH
static const uint8_t *passthrough_report_descriptor(uint8_t instance);
#if CONFIG_APP_USB_PROXY
static uint16_t proxy_get_cached_input(uint8_t instance, uint8_t report_id,
                                        uint8_t *buffer, uint16_t requested);
static uint16_t proxy_get_physical(uint8_t instance, hid_report_type_t type,
                                    uint8_t report_id, uint8_t *buffer, uint16_t requested);
#endif
#endif

/* TinyUSB HID callbacks serve Cyclone interface 1 in gamepad mode and passthrough HID otherwise. */
uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
#if CONFIG_APP_USB_PASSTHROUGH
    if (s_descriptor_passthrough) return passthrough_report_descriptor(instance);
#endif
    return s_cyclone_hid_report_desc;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type,
                               uint8_t *buffer, uint16_t reqlen)
{
    (void)instance;
#if CONFIG_APP_USB_PROXY
    if (s_descriptor_passthrough && usb_pad_proxy_active()) {
        if (type == HID_REPORT_TYPE_INPUT)
            return proxy_get_cached_input(instance, report_id, buffer, reqlen);
        if (type == HID_REPORT_TYPE_FEATURE || type == HID_REPORT_TYPE_OUTPUT)
            return proxy_get_physical(instance, type, report_id, buffer, reqlen);
    }
#endif
    (void)report_id;
    (void)type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type,
                           uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance;
    (void)type;
#if CONFIG_APP_USB_PASSTHROUGH
    if (s_descriptor_passthrough) {
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_RECEIVER
        if (usb_pad_proxy_active() && buffer && bufsize &&
            (type == HID_REPORT_TYPE_OUTPUT || type == HID_REPORT_TYPE_FEATURE)) {
            uint8_t addr = 0, iface = 0;
            if (usb_pad_proxy_source_instance(instance, &addr, &iface))
                (void)chip_link_proxy_send_set_report(addr, iface,
                        (uint8_t)type, report_id, buffer, bufsize);
            return;
        }
#endif
#if CONFIG_APP_LINK_RECEIVER && CONFIG_APP_LINK_BACKCHANNEL
        if (type == HID_REPORT_TYPE_OUTPUT && report_id == PT_REPORT_ID_KBD &&
            buffer && bufsize >= 1) {
            /* The standard 1-byte keyboard LED report is the only output
             * control forwarded by the generic native HID identity. */
            chip_link_send_keyboard_leds(buffer[0]);
        }
#endif
        return;
    }
#endif
    if (!buffer || !bufsize) return;

    const uint8_t *payload = buffer;
    size_t payload_len = bufsize;
    if (report_id == 0 && buffer[0] == CYCLONE_REPORT_COMMAND) {
        report_id = buffer[0];
        payload++;
        payload_len--;
    }
    if (report_id == CYCLONE_REPORT_COMMAND) {
        cyclone_handle_command(payload, payload_len);
    }
}

/*
 * TinyUSB calls this weak hook while initialising and adds whatever we return to its driver
 * list. This is the documented way to add a class the stack does not know, without forking
 * it (tinyusb README, "usbd_app_driver_get_cb").
 */
usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &s_xinput_driver;
}

/* ---------------------------------------------------------------------- public */

bool usb_pad_is_ready(void)
{
    return s_mounted && tud_mounted();
}

void usb_pad_get_rumble(uint8_t *left, uint8_t *right)
{
    if (left) {
        *left = s_rumble_left;
    }
    if (right) {
        *right = s_rumble_right;
    }
}

/* The mapper already produces full-resolution axes. Apply the Y-axis sign flip
 * exactly once at the USB boundary; do not quantize and re-expand the values. */
bool usb_pad_send(const gamepad_state_t *state)
{
    if (!usb_pad_is_ready()) {
        return false;
    }

    uint8_t r[XINPUT_IN_REPORT_LEN];
    xinput_encode_report(state, r);
    cyclone_hid_service(state);

    if (s_last_report_valid && memcmp(r, s_last_report, sizeof(r)) == 0) {
        return true; /* nothing changed since the last successfully queued report */
    }
    if (usbd_edpt_busy(0, XINPUT_EP_IN)) {
        s_usb_reports_busy++;
        return false; /* previous report still in flight; the next tick will carry this one */
    }

    memcpy(s_report, r, sizeof(r));
    if (!usbd_edpt_xfer(0, XINPUT_EP_IN, s_report, sizeof(s_report), false)) {
        s_usb_reports_busy++;
        return false;
    }
    s_usb_reports_queued++;
    memcpy(s_last_report, r, sizeof(r));
    s_last_report_valid = true;
    return true;
}

/* ----------------------------------------------------------------------- start */

#if CONFIG_APP_USB_PASSTHROUGH

/* ------------------------------------------------ passthrough identity (HID) */

/*
 * The second identity: a plain HID keyboard and mouse, so the real devices reach the PC
 * unchanged. See usb_pad.h for why this cannot be the same USB device as the pad.
 *
 * VID 0x303A is Espressif's, and 0x4004 is what esp_tinyusb itself computes for a HID-only
 * device (0x4000 with the HID class bit set). Picking a value from that scheme rather than
 * inventing one avoids squatting on somebody else's product ID.
 */
#define PT_EP_IN            0x81 /* separate identity; endpoint numbering is independent */

static const uint8_t s_passthrough_hid_report_desc[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(PT_REPORT_ID_KBD)),
    /* Generic relative HID mouse with 16-bit X/Y and 8-bit wheel. */
    0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x85,PT_REPORT_ID_MOUSE,
    0x09,0x01, 0xA1,0x00,
    0x05,0x09, 0x19,0x01, 0x29,0x05, 0x15,0x00, 0x25,0x01,
    0x75,0x01, 0x95,0x05, 0x81,0x02,
    0x75,0x03, 0x95,0x01, 0x81,0x01,
    0x05,0x01, 0x09,0x30, 0x09,0x31,
    0x16,0x00,0x80, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x02, 0x81,0x06,
    0x09,0x38, 0x15,0x80, 0x25,0x7F, 0x75,0x08, 0x95,0x01, 0x81,0x06,
    0xC0,0xC0,
    /* Consumer Control: one 16-bit usage from the physical keyboard media interface. */
    0x05,0x0C, 0x09,0x01, 0xA1,0x01, 0x85,PT_REPORT_ID_CONSUMER,
    0x15,0x00, 0x26,0xFF,0x03, 0x19,0x00, 0x2A,0xFF,0x03,
    0x75,0x10, 0x95,0x01, 0x81,0x00, 0xC0,
};


#if CONFIG_APP_USB_PROXY
#include "hid_descriptor_validate.h"
#include "freertos/queue.h"
/* Native HID report proxy retains ESP32-KK's USB device identity.
 * It handles up to two selected Full-Speed HID interfaces, not arbitrary
 * vendor/non-HID USB device cloning. */
typedef struct {
    uint8_t source_address, source_interface, length;
    uint8_t bytes[64];
} proxy_hid_report_t;
static QueueHandle_t s_proxy_reports;
/* On-demand physical GET_REPORT is serialized separately from the report
 * pipeline. An unanswered physical request returns zero, never guessed bytes. */
static SemaphoreHandle_t s_proxy_get_done;
static SemaphoreHandle_t s_proxy_get_mutex;
static portMUX_TYPE s_proxy_get_lock = portMUX_INITIALIZER_UNLOCKED;
static link_proxy_get_rx_t s_proxy_get_rx;
static uint8_t s_proxy_get_next_token;
static uint32_t s_proxy_get_timeouts;
static uint8_t s_proxy_report_descriptor[1024];
static uint16_t s_proxy_report_length;
static uint8_t s_proxy_addr, s_proxy_iface;
static bool s_proxy_ids;
/* Host slot 1 can become USB instance 0 when slot 0 is absent. */
static uint8_t s_proxy_second_descriptor[1024];
static uint16_t s_proxy_second_length;
static uint8_t s_proxy_second_addr, s_proxy_second_iface;
static bool s_proxy_second_ids;
static bool s_proxy_active;
static volatile bool s_proxy_requested;
static volatile bool s_proxy_pending;
static uint8_t s_proxy_pending_desc[1024];
static uint16_t s_proxy_pending_len;
static uint8_t s_proxy_pending_addr, s_proxy_pending_iface, s_proxy_pending_slot;
/* Metadata comes only from actual attached HID devices over CRC-validated
 * descriptors; never accept arbitrary VID/PID from BLE or JSON profiles. */
static usb_physical_identity_t s_proxy_identities[USB_IDENTITY_SLOTS];
static volatile bool s_proxy_identity_requested;
static volatile bool s_proxy_identity_dirty;
static bool s_proxy_identity_applied;
static portMUX_TYPE s_proxy_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t s_proxy_dropped;
typedef struct {
    uint8_t instance;
    uint8_t report_id;
    uint8_t size;
    uint8_t payload[64];
    bool present;
} proxy_input_cache_t;
static proxy_input_cache_t s_proxy_input_cache[8];
static uint8_t s_proxy_input_cache_cursor;
static portMUX_TYPE s_proxy_cache_lock = portMUX_INITIALIZER_UNLOCKED;
static void proxy_cache_input(uint8_t instance, uint8_t id,
                              const uint8_t *payload, uint8_t length)
{
    if (!payload || length > 64) return;
    taskENTER_CRITICAL(&s_proxy_cache_lock);
    proxy_input_cache_t *entry = NULL;
    for (int i = 0; i < 8; ++i)
        if (s_proxy_input_cache[i].present &&
            s_proxy_input_cache[i].report_id == id &&
            s_proxy_input_cache[i].instance == instance) {
            entry = &s_proxy_input_cache[i]; break;
        }
    if (!entry) entry = &s_proxy_input_cache[s_proxy_input_cache_cursor++ % 8];
    entry->present = true;
    entry->instance = instance;
    entry->report_id = id;
    entry->size = length;
    memcpy(entry->payload, payload, length);
    taskEXIT_CRITICAL(&s_proxy_cache_lock);
}
void usb_pad_proxy_get_report_reply(const uint8_t *packet, uint8_t len)
{
    if (!packet || !len) return;
    bool completed = false;
    taskENTER_CRITICAL(&s_proxy_get_lock);
    const link_proxy_get_result_t result = link_proxy_get_feed(&s_proxy_get_rx, packet, len);
    completed = result == LINK_PROXY_GET_READY || result == LINK_PROXY_GET_FAILED;
    taskEXIT_CRITICAL(&s_proxy_get_lock);
    if (completed && s_proxy_get_done) xSemaphoreGive(s_proxy_get_done);
}

/* TinyUSB calls this on its own task. The UART and physical USB workers are
 * independent tasks. Keep EP0 control completion bounded to 180 milliseconds:
 * a missing/unsupported physical request must never hang USB indefinitely. */
static uint16_t proxy_get_physical(uint8_t instance, hid_report_type_t type,
                                    uint8_t report_id, uint8_t *buffer, uint16_t requested)
{
    uint8_t addr = 0, iface = 0;
    if (!buffer || !requested || !s_proxy_active || !s_proxy_get_mutex ||
        !s_proxy_get_done ||
        (type != HID_REPORT_TYPE_FEATURE && type != HID_REPORT_TYPE_OUTPUT) ||
        !chip_link_peer_alive() ||
        !usb_pad_proxy_source_instance(instance, &addr, &iface))
        return 0;

    if (xSemaphoreTake(s_proxy_get_mutex, 0) != pdTRUE)
        return 0;
    /* A timed-out stale completion cannot answer a new token. */
    while (xSemaphoreTake(s_proxy_get_done, 0) == pdTRUE) {}
    const uint8_t token = ++s_proxy_get_next_token;
    taskENTER_CRITICAL(&s_proxy_get_lock);
    link_proxy_get_begin(&s_proxy_get_rx, token);
    taskEXIT_CRITICAL(&s_proxy_get_lock);
    const uint8_t limit = requested > 64 ? 64 : (uint8_t)requested;
    uint16_t count = 0;
    if (chip_link_proxy_send_get_report(token, addr, iface,
                                        (uint8_t)type, report_id, limit) &&
        xSemaphoreTake(s_proxy_get_done, pdMS_TO_TICKS(180)) == pdTRUE) {
        taskENTER_CRITICAL(&s_proxy_get_lock);
        if (!s_proxy_get_rx.pending && s_proxy_get_rx.status == 0 &&
            s_proxy_get_rx.position && s_proxy_get_rx.position <= limit) {
            count = s_proxy_get_rx.position;
            memcpy(buffer, s_proxy_get_rx.data, count);
        }
        taskEXIT_CRITICAL(&s_proxy_get_lock);
    } else {
        ++s_proxy_get_timeouts;
    }
    taskENTER_CRITICAL(&s_proxy_get_lock);
    s_proxy_get_rx.pending = false;
    taskEXIT_CRITICAL(&s_proxy_get_lock);
    xSemaphoreGive(s_proxy_get_mutex);
    return count;
}

static uint16_t proxy_get_cached_input(uint8_t instance, uint8_t report_id,
                                        uint8_t *buffer, uint16_t requested)
{
    if (!buffer || !requested) return 0;
    uint16_t size = 0;
    taskENTER_CRITICAL(&s_proxy_cache_lock);
    for (int i = 0; i < 8; ++i) {
        const proxy_input_cache_t *entry = &s_proxy_input_cache[i];
        if (!entry->present || entry->report_id != report_id ||
            entry->instance != instance) continue;
        size = entry->size < requested ? entry->size : requested;
        memcpy(buffer, entry->payload, size);
        break;
    }
    taskEXIT_CRITICAL(&s_proxy_cache_lock);
    return size;
}

#if CFG_TUD_HID < 2
#error "Bidirectional native HID proxy requires two TinyUSB HID instances"
#endif
static uint8_t s_proxy_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1,1,0,TUD_CONFIG_DESC_LEN+TUD_HID_DESC_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP,100),
    TUD_HID_DESCRIPTOR(0,0,HID_ITF_PROTOCOL_NONE,1024,
                       0x81,CFG_TUD_HID_EP_BUFSIZE,1)
};
static uint8_t s_proxy_configuration_two[] = {
    TUD_CONFIG_DESCRIPTOR(1,2,0,TUD_CONFIG_DESC_LEN+2*TUD_HID_DESC_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP,100),
    TUD_HID_DESCRIPTOR(0,0,HID_ITF_PROTOCOL_NONE,1024,
                       0x81,CFG_TUD_HID_EP_BUFSIZE,1),
    TUD_HID_DESCRIPTOR(1,0,HID_ITF_PROTOCOL_NONE,1024,
                       0x82,CFG_TUD_HID_EP_BUFSIZE,1),
};
static uint8_t proxy_iface_count(void)
{
    return (s_proxy_report_length ? 1u : 0u) +
           (s_proxy_second_length ? 1u : 0u);
}
static bool proxy_present(void) { return proxy_iface_count() != 0; }
/* Keep HID subclass/protocol of the actual attached report interfaces.
 * The interface numbers and endpoints are still bridge-generated. */
static void proxy_refresh_iface_protocols(void)
{
    const unsigned first = s_proxy_report_length ? 0u : 1u;
    const unsigned second = 1u;
    const bool first_ok = s_proxy_identities[first].valid &&
        s_proxy_identities[first].address ==
            (first == 0 ? s_proxy_addr : s_proxy_second_addr) &&
        s_proxy_identities[first].iface ==
            (first == 0 ? s_proxy_iface : s_proxy_second_iface);
    const uint8_t subclass = first_ok ? s_proxy_identities[first].sub_class : 0;
    const uint8_t protocol = first_ok ? s_proxy_identities[first].protocol : 0;
    s_proxy_configuration[TUD_CONFIG_DESC_LEN + 6] = subclass;
    s_proxy_configuration[TUD_CONFIG_DESC_LEN + 7] = protocol;
    s_proxy_configuration_two[TUD_CONFIG_DESC_LEN + 6] = subclass;
    s_proxy_configuration_two[TUD_CONFIG_DESC_LEN + 7] = protocol;
    const bool second_ok = s_proxy_identities[second].valid &&
        s_proxy_identities[second].address == s_proxy_second_addr &&
        s_proxy_identities[second].iface == s_proxy_second_iface;
    const size_t offset = TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN;
    s_proxy_configuration_two[offset + 6] =
        second_ok ? s_proxy_identities[second].sub_class : 0;
    s_proxy_configuration_two[offset + 7] =
        second_ok ? s_proxy_identities[second].protocol : 0;
}
static void proxy_invalidate_identity_locked(uint8_t slot)
{
    if (slot >= USB_IDENTITY_SLOTS) return;
    /* Never reuse an identity after a source replacement, disconnect or
     * link-loss: addresses can be reallocated to a different peripheral. */
    s_proxy_identities[slot].valid = false;
    s_proxy_identity_dirty = true;
}
static bool proxy_choose_identity(usb_physical_identity_t *chosen)
{
    const bool present[2] = {s_proxy_report_length != 0, s_proxy_second_length != 0};
    const uint8_t addresses[2] = {s_proxy_addr, s_proxy_second_addr};
    const uint8_t ifaces[2] = {s_proxy_iface, s_proxy_second_iface};
    return usb_identity_select(s_proxy_identities, present, addresses, ifaces, chosen);
}
static uint8_t proxy_instance_from_source(uint8_t address, uint8_t iface)
{
    if (s_proxy_report_length && address == s_proxy_addr && iface == s_proxy_iface)
        return 0;
    if (s_proxy_second_length && address == s_proxy_second_addr &&
        iface == s_proxy_second_iface)
        return s_proxy_report_length ? 1u : 0u;
    return 0xffu;
}
static bool proxy_report_ids(const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length;) {
        const uint8_t prefix = data[i++];
        if (prefix == 0xfe) {
            if (length - i < 2) return false;
            i += (size_t)data[i] + 2;
            if (i > length) return false;
        } else {
            unsigned size = prefix & 3u;
            if (size == 3) size = 4;
            if (length - i < size) return false;
            if ((prefix & 0xfcu) == 0x84u) return true;
            i += size;
        }
    }
    return false;
}
void usb_pad_proxy_request(bool enable) { s_proxy_requested = enable; }
void usb_pad_proxy_identity_request(bool enable)
{
    if (s_proxy_identity_requested != enable) {
        s_proxy_identity_requested = enable;
        s_proxy_identity_dirty = true;
    }
}
void usb_pad_proxy_identity_status(uint8_t status[12])
{
    if (!status) return;
    memset(status, 0, 12);
    usb_physical_identity_t chosen = {0};
    taskENTER_CRITICAL(&s_proxy_lock);
    const bool eligible = proxy_choose_identity(&chosen);
    status[0] = 1;
    status[1] = (s_proxy_identity_requested ? 1u : 0u) |
                (eligible ? 2u : 0u) |
                (s_proxy_identity_applied ? 4u : 0u) |
                (s_proxy_active ? 8u : 0u);
    status[2] = proxy_iface_count();
    if (eligible) {
        status[3] = chosen.address;
        status[4] = (uint8_t)chosen.vid;
        status[5] = (uint8_t)(chosen.vid >> 8);
        status[6] = (uint8_t)chosen.pid;
        status[7] = (uint8_t)(chosen.pid >> 8);
        status[8] = chosen.manufacturer[0] != 0;
        status[9] = chosen.product[0] != 0;
        status[10] = chosen.serial[0] != 0;
    }
    taskEXIT_CRITICAL(&s_proxy_lock);
}
bool usb_pad_proxy_identity_received(uint8_t slot, uint8_t address, uint8_t iface,
                                     const uint8_t *metadata, uint16_t length)
{
    if (slot >= USB_IDENTITY_SLOTS) return false;
    usb_physical_identity_t received = {0};
    if (!usb_identity_decode(metadata, length, &received)) return false;
    received.address = address;
    received.iface = iface;
    taskENTER_CRITICAL(&s_proxy_lock);
    if (memcmp(&s_proxy_identities[slot], &received, sizeof(received))) {
        s_proxy_identities[slot] = received;
        s_proxy_identity_dirty = true;
    }
    taskEXIT_CRITICAL(&s_proxy_lock);
    return true;
}
bool usb_pad_proxy_available(void) { return proxy_present(); }
bool usb_pad_proxy_active(void) { return s_proxy_active; }
uint32_t usb_pad_proxy_drops(void) { return s_proxy_dropped; }
bool usb_pad_proxy_source_instance(uint8_t instance, uint8_t *address, uint8_t *iface)
{
    if (!s_proxy_active || !address || !iface || instance >= proxy_iface_count()) return false;
    if (s_proxy_report_length && instance == 0) {
        *address = s_proxy_addr; *iface = s_proxy_iface;
    } else {
        *address = s_proxy_second_addr; *iface = s_proxy_second_iface;
    }
    return true;
}
bool usb_pad_proxy_source(uint8_t *address, uint8_t *iface)
{
    return usb_pad_proxy_source_instance(0, address, iface);
}
void usb_pad_proxy_status(uint8_t output[12])
{
    memset(output, 0, 12);
    output[0] = 1;
    output[1] = (s_proxy_requested ? 1u : 0u) |
                (proxy_present() ? 2u : 0u) | (s_proxy_active ? 4u : 0u);
    const bool primary = s_proxy_report_length != 0;
    const uint16_t len = primary ? s_proxy_report_length : s_proxy_second_length;
    output[2] = primary ? s_proxy_addr : s_proxy_second_addr;
    output[3] = primary ? s_proxy_iface : s_proxy_second_iface;
    output[4] = (uint8_t)len; output[5] = (uint8_t)(len >> 8);
    output[6] = (uint8_t)s_proxy_dropped;
    output[7] = (uint8_t)(s_proxy_dropped >> 8);
    output[8] = (uint8_t)(s_proxy_dropped >> 16);
    output[9] = (uint8_t)(s_proxy_dropped >> 24);
    output[10] = proxy_iface_count();
    output[11] = 2;
}
bool usb_pad_proxy_descriptor_received(uint8_t slot, uint8_t address, uint8_t iface,
                                       const uint8_t *data, uint16_t length)
{
    if (slot >= 2 || !data || !length || length > sizeof(s_proxy_pending_desc) ||
        hid_descriptor_validate(data, length, CFG_TUD_HID_EP_BUFSIZE) != HID_DESCRIPTOR_VALID)
        return false;
    bool ok = false;
    taskENTER_CRITICAL(&s_proxy_lock);
    if (!s_proxy_pending) {
        proxy_invalidate_identity_locked(slot);
        memcpy(s_proxy_pending_desc, data, length);
        s_proxy_pending_len = length;
        s_proxy_pending_slot = slot;
        s_proxy_pending_addr = address;
        s_proxy_pending_iface = iface;
        s_proxy_pending = true;
        ok = true;
    }
    taskEXIT_CRITICAL(&s_proxy_lock);
    return ok;
}
void usb_pad_proxy_detached(uint8_t slot, uint8_t address, uint8_t iface)
{
    if (slot >= 2) return;
    taskENTER_CRITICAL(&s_proxy_lock);
    proxy_invalidate_identity_locked(slot);
    s_proxy_identity_requested = false; /* A replacement device needs fresh consent. */
    if (!s_proxy_pending) {
        s_proxy_pending_slot = slot;
        s_proxy_pending_addr = address;
        s_proxy_pending_iface = iface;
        s_proxy_pending_len = 0;
        s_proxy_pending = true;
    } else {
        /* A lost detach cannot leave a held key in the raw USB identity. */
        s_proxy_requested = false;
        ++s_proxy_dropped;
    }
    taskEXIT_CRITICAL(&s_proxy_lock);
}
bool usb_pad_proxy_raw_input(uint8_t address, uint8_t iface,
                              const uint8_t *data, uint8_t length)
{
    if (!data || !length || length > 64 || !s_proxy_reports || !s_proxy_active ||
        proxy_instance_from_source(address, iface) == 0xffu) return false;
    proxy_hid_report_t next = {
        .source_address = address, .source_interface = iface, .length = length
    };
    memcpy(next.bytes, data, length);
    if (xQueueSend(s_proxy_reports, &next, 0) != pdTRUE) {
        ++s_proxy_dropped;
        s_proxy_requested = false;
        ESP_LOGW(TAG, "raw HID queue overflow; forcing generic re-enumeration");
        return false;
    }
    return true;
}
static void proxy_flush_one(void)
{
    if (!s_proxy_active || !s_proxy_reports) return;
    proxy_hid_report_t next;
    if (xQueuePeek(s_proxy_reports, &next, 0) != pdTRUE) return;
    const uint8_t instance = proxy_instance_from_source(next.source_address,
                                                        next.source_interface);
    if (instance >= proxy_iface_count()) {
        (void)xQueueReceive(s_proxy_reports, &next, 0);
        ++s_proxy_dropped;
        s_proxy_requested = false;
        return;
    }
    if (!tud_hid_n_ready(instance)) return;
    const bool ids = s_proxy_report_length && instance == 0 ?
                     s_proxy_ids : s_proxy_second_ids;
    const uint8_t id = ids ? next.bytes[0] : 0;
    if (ids && (!id || next.length < 2)) {
        (void)xQueueReceive(s_proxy_reports, &next, 0);
        ++s_proxy_dropped;
        s_proxy_requested = false;
        return;
    }
    const uint8_t offset = ids ? 1 : 0;
    if (tud_hid_n_report(instance, id, next.bytes + offset, next.length - offset)) {
        proxy_cache_input(instance, id, next.bytes + offset, next.length - offset);
        (void)xQueueReceive(s_proxy_reports, &next, 0);
        ++s_usb_reports_queued;
    } else ++s_usb_reports_busy;
}
/* Install only while USB is detached: report maps and interface counts
 * must never change during an enumerated host session. */
static void proxy_install_pending(void)
{
    bool updated = false;
    taskENTER_CRITICAL(&s_proxy_lock);
    if (s_proxy_pending) {
        const bool first = s_proxy_pending_slot == 0;
        uint8_t *dst = first ? s_proxy_report_descriptor : s_proxy_second_descriptor;
        uint16_t *size = first ? &s_proxy_report_length : &s_proxy_second_length;
        uint8_t *addr = first ? &s_proxy_addr : &s_proxy_second_addr;
        uint8_t *iface = first ? &s_proxy_iface : &s_proxy_second_iface;
        bool *has_ids = first ? &s_proxy_ids : &s_proxy_second_ids;
        if (s_proxy_pending_len ||
            (*size && *addr == s_proxy_pending_addr &&
             *iface == s_proxy_pending_iface)) {
            if (*size && (*addr != s_proxy_pending_addr ||
                          *iface != s_proxy_pending_iface)) {
                s_proxy_identities[s_proxy_pending_slot].valid = false;
                s_proxy_identity_dirty = true;
            }
            *size = s_proxy_pending_len;
            if (*size) {
                memcpy(dst, s_proxy_pending_desc, *size);
                *addr = s_proxy_pending_addr;
                *iface = s_proxy_pending_iface;
                *has_ids = proxy_report_ids(dst, *size);
            } else {
                *has_ids = false;
            }
            updated = true;
        }
        s_proxy_pending = false;
    }
    taskEXIT_CRITICAL(&s_proxy_lock);
    if (!updated) return;

    const size_t first_off = TUD_CONFIG_DESC_LEN + 9 + 7;
    const uint16_t first_len = s_proxy_report_length ?
        s_proxy_report_length : s_proxy_second_length;
    s_proxy_configuration[first_off] = (uint8_t)first_len;
    s_proxy_configuration[first_off + 1] = (uint8_t)(first_len >> 8);
    s_proxy_configuration_two[first_off] = (uint8_t)s_proxy_report_length;
    s_proxy_configuration_two[first_off + 1] =
        (uint8_t)(s_proxy_report_length >> 8);
    const size_t second_off = TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + 9 + 7;
    s_proxy_configuration_two[second_off] = (uint8_t)s_proxy_second_length;
    s_proxy_configuration_two[second_off + 1] =
        (uint8_t)(s_proxy_second_length >> 8);

    if (s_proxy_reports) xQueueReset(s_proxy_reports);
    taskENTER_CRITICAL(&s_proxy_cache_lock);
    memset(s_proxy_input_cache, 0, sizeof(s_proxy_input_cache));
    s_proxy_input_cache_cursor = 0;
    taskEXIT_CRITICAL(&s_proxy_cache_lock);
}
#endif
static const uint8_t *passthrough_report_descriptor(uint8_t instance)
{
#if CONFIG_APP_USB_PROXY
    if (s_proxy_active) {
        if (s_proxy_report_length && instance == 0) return s_proxy_report_descriptor;
        if (s_proxy_second_length &&
            instance == (s_proxy_report_length ? 1u : 0u))
            return s_proxy_second_descriptor;
    }
#else
    (void)instance;
#endif
    return s_passthrough_hid_report_desc;
}

static const tusb_desc_device_t s_hid_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    /* Class is declared per interface, not per device, so the host reads the HID interface. */
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x303A,
    .idProduct = 0x4004,
    .bcdDevice = 0x0100,
    .iManufacturer = 0x01,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

/*
 * Endpoint interval 1 ms, matching the Cyclone profile's fast IN cadence. Here nothing
 * forces us to copy another device byte for byte, and the FreeRTOS tick is 1 kHz, so 1 ms is
 * expressible and useful: a mouse passed through to the desktop benefits from it directly,
 * whereas a stick position is a filtered value that does not.
 */
#define PT_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)

static const uint8_t s_hid_config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, PT_CONFIG_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, sizeof(s_passthrough_hid_report_desc), PT_EP_IN,
                       CFG_TUD_HID_EP_BUFSIZE, 1),
};

static const char *s_hid_strings[] = {
    (const char[]){0x09, 0x04}, /* 0x0409 English (US) */
    "esp32-hid-gamepad-bridge",
    "Bridge passthrough",
    "08FEC93",
};
#if CONFIG_APP_USB_PROXY
/* Populated only while TinyUSB is uninstalled, never while enumerated. */
static tusb_desc_device_t s_attached_hid_desc;
static usb_physical_identity_t s_attached_identity;
static const char *s_attached_hid_strings[4];
#endif

/* -------------------------------------------------------- mode switching */

static volatile bool s_want_passthrough;
static bool s_passthrough;

/* Mouse motion that did not fit into a report yet. Carried over rather than dropped, so a
 * fast flick is not truncated by the one-report-in-flight limit. */
static int32_t s_pt_dx, s_pt_dy, s_pt_wheel;
static hid_transition_queue_t s_pt_queue;
static hid_transition_t s_pt_last_sent;
static bool s_pt_host_mounted;

void usb_pad_request_mode(bool passthrough)
{
    s_want_passthrough = passthrough;
}

#endif /* CONFIG_APP_USB_PASSTHROUGH - descriptors, callbacks and the mode request */

/* ------------------------------------------------------------------ installation */

/*
 * The ONLY place that installs the USB device stack, used both at startup and by the identity
 * switch. Deliberately one function: two copies of this configuration would be two descriptions
 * of one thing, which is the exact shape of the bug in AGENTS.md 4.38 - the mapper that was
 * compiled by one condition and started by another.
 */
static esp_err_t install_identity(bool passthrough)
{
    /* The first completion in a re-enumerated USB session has no prior interval. */
    __atomic_store_n(&s_usb_last_completion_us, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&s_usb_completion_interval_us, 0, __ATOMIC_RELAXED);
#if CONFIG_APP_USB_PROXY
    taskENTER_CRITICAL(&s_proxy_get_lock);
    s_proxy_get_rx.pending = false;
    taskEXIT_CRITICAL(&s_proxy_get_lock);
#endif
#if CONFIG_APP_USB_PASSTHROUGH
    s_descriptor_passthrough = passthrough;
#if CONFIG_APP_USB_PROXY
    s_proxy_active = passthrough && s_proxy_requested && proxy_present();
    proxy_refresh_iface_protocols();
    taskENTER_CRITICAL(&s_proxy_lock);
    const bool have_identity = proxy_choose_identity(&s_attached_identity);
    s_proxy_identity_applied = s_proxy_active && s_proxy_identity_requested && have_identity;
    s_proxy_identity_dirty = false;
    taskEXIT_CRITICAL(&s_proxy_lock);
    if (s_proxy_identity_applied) {
        s_attached_hid_desc = s_hid_device_desc;
        s_attached_hid_desc.idVendor = s_attached_identity.vid;
        s_attached_hid_desc.idProduct = s_attached_identity.pid;
        s_attached_hid_desc.iManufacturer = s_attached_identity.manufacturer[0] ? 1u : 0u;
        s_attached_hid_desc.iProduct = s_attached_identity.product[0] ? 2u : 0u;
        s_attached_hid_desc.iSerialNumber = s_attached_identity.serial[0] ? 3u : 0u;
        s_attached_hid_strings[0] = s_hid_strings[0];
        s_attached_hid_strings[1] = s_attached_identity.manufacturer;
        s_attached_hid_strings[2] = s_attached_identity.product;
        s_attached_hid_strings[3] = s_attached_identity.serial;
        ESP_LOGI(TAG, "physical HID identity opt-in: %04x:%04x (source addr=%u)",
                 s_attached_identity.vid, s_attached_identity.pid,
                 s_attached_identity.address);
    }
#endif
#else
    (void)passthrough;
#endif
    const tinyusb_config_t cfg = {
#if CONFIG_APP_USB_PASSTHROUGH
        .device_descriptor = passthrough
#if CONFIG_APP_USB_PROXY
            ? (s_proxy_identity_applied ? &s_attached_hid_desc : &s_hid_device_desc)
#else
            ? &s_hid_device_desc
#endif
            : &s_device_desc,
        .string_descriptor = passthrough
#if CONFIG_APP_USB_PROXY
            ? (s_proxy_identity_applied ? s_attached_hid_strings : s_hid_strings)
#else
            ? s_hid_strings
#endif
            : s_strings,
        .string_descriptor_count =
            passthrough ? (int)(sizeof(s_hid_strings) / sizeof(s_hid_strings[0]))
                        : (int)(sizeof(s_strings) / sizeof(s_strings[0])),
        .configuration_descriptor = passthrough
#if CONFIG_APP_USB_PROXY
                                 ? (s_proxy_active ? (proxy_iface_count() == 2 ? s_proxy_configuration_two :
                                     s_proxy_configuration) : s_hid_config_desc)
#else
                                 ? s_hid_config_desc
#endif
                                 : s_config_desc,
#else
        .device_descriptor = &s_device_desc,
        .string_descriptor = s_strings,
        .string_descriptor_count = (int)(sizeof(s_strings) / sizeof(s_strings[0])),
        .configuration_descriptor = s_config_desc,
#endif
        .external_phy = false,
        .self_powered = false,
    };
    return tinyusb_driver_install(&cfg);
}

#if CONFIG_APP_USB_PASSTHROUGH

bool usb_pad_service_mode(void)
{
#if CONFIG_APP_USB_PROXY
    /* A lost input board cannot guarantee release reports from a physical
     * keyboard or mouse. Drop the raw identity and re-enumerate generic HID. */
    if (s_proxy_active && !chip_link_peer_alive()) {
        ESP_LOGW(TAG, "proxy peer lost; reverting to generic HID identity");
        s_proxy_requested = false;
        ++s_proxy_dropped;
        taskENTER_CRITICAL(&s_proxy_lock);
        for (unsigned i = 0; i < USB_IDENTITY_SLOTS; ++i)
            proxy_invalidate_identity_locked((uint8_t)i);
        s_proxy_identity_requested = false;
        taskEXIT_CRITICAL(&s_proxy_lock);
    }
    const bool pending = s_proxy_pending;
    const bool desired = s_want_passthrough && s_proxy_requested &&
                         (proxy_present() || pending);
    if (s_want_passthrough == s_passthrough &&
        (!s_passthrough || s_proxy_active == desired) &&
        !(s_proxy_active && (pending || s_proxy_identity_dirty))) {
        if (pending && !s_proxy_active) proxy_install_pending();
        return s_passthrough;
    }
#else
    if (s_want_passthrough == s_passthrough) {
        return s_passthrough;
    }
#endif

    const bool target = s_want_passthrough;
    ESP_LOGI(TAG, "switching USB identity to %s", target ? "passthrough (HID)" : "gamepad (XInput)");

    /*
     * No neutral report is sent before tearing the pad down, and that is deliberate: a
     * disconnect makes XInput report the controller as gone, so there is no last-known state
     * for a game to act on. A report queued microseconds before the teardown would most likely
     * not reach the host anyway, and pretending otherwise would be misleading.
     */
    esp_err_t err = tinyusb_driver_uninstall();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_uninstall failed: %s - staying in the current mode",
                 esp_err_to_name(err));
        s_want_passthrough = s_passthrough; /* do not retry every tick */
        return s_passthrough;
    }

    s_mounted = false;
    s_last_report_valid = false;
#if CONFIG_APP_USB_PROXY
    if (s_proxy_pending) proxy_install_pending();
#endif
    err = install_identity(target);
    if (err != ESP_OK) {
        /*
         * Both identities must not be down: that would leave the PC with no device at all and
         * no way to ask for one, because the hotkey arrives over the link into this very chip.
         * Fall back to the pad, which is the identity verified on hardware.
         */
        ESP_LOGE(TAG, "install of the %s identity failed: %s - falling back to the pad",
                 target ? "passthrough" : "gamepad", esp_err_to_name(err));
        if (install_identity(false) == ESP_OK) {
            s_passthrough = false;
            s_want_passthrough = false;
        }
        return s_passthrough;
    }

    s_passthrough = target;
    hid_transition_queue_clear(&s_pt_queue);
    memset(&s_pt_last_sent, 0, sizeof(s_pt_last_sent));
    s_pt_host_mounted = false;
    s_pt_dx = s_pt_dy = s_pt_wheel = 0;
    return s_passthrough;
}

/* ------------------------------------------------------ passthrough reports */

bool usb_pad_send_passthrough(const hid_input_state_t *state)
{
    if (!state) return false;
#if CONFIG_APP_USB_PROXY
    if (s_proxy_active) {
        proxy_flush_one();
        return tud_mounted();
    }
#endif
    /* Mouse motion is relative and additive; held keys and buttons are ordered
     * absolute transitions. Do not merge those two fundamentally different types. */
    s_pt_dx = input_accum_saturating_add(s_pt_dx, state->mouse_dx);
    s_pt_dy = input_accum_saturating_add(s_pt_dy, state->mouse_dy);
    s_pt_wheel = input_accum_saturating_add(s_pt_wheel, state->mouse_wheel);

    if (!tud_mounted()) {
        /* A new USB host session must not replay actions from the old session. */
        s_pt_dx = s_pt_dy = s_pt_wheel = 0;
        hid_transition_queue_clear(&s_pt_queue);
        memset(&s_pt_last_sent, 0, sizeof(s_pt_last_sent));
        s_pt_host_mounted = false;
        return false;
    }
    if (!s_pt_host_mounted) {
        hid_transition_queue_clear(&s_pt_queue);
        memset(&s_pt_last_sent, 0, sizeof(s_pt_last_sent));
        s_pt_host_mounted = true;
    }
    hid_transition_t wanted = hid_transition_from_input(state);
    hid_transition_queue_push(&s_pt_queue, &wanted);

    if (!tud_hid_ready()) {
        s_usb_reports_busy++;
        return false;
    }

    hid_transition_t next;
    while (hid_transition_queue_peek(&s_pt_queue, &next)) {
        if (next.modifiers != s_pt_last_sent.modifiers ||
            memcmp(next.keys, s_pt_last_sent.keys, HID_KEYS_MAX) != 0) {
            if (!tud_hid_keyboard_report(PT_REPORT_ID_KBD, next.modifiers, next.keys)) {
                s_usb_reports_busy++;
                return false;
            }
            const uint8_t trace_kbd[8] = {
                next.modifiers, 0,
                next.keys[0], next.keys[1], next.keys[2],
                next.keys[3], next.keys[4], next.keys[5]
            };
            input_trace_record_input(INPUT_TRACE_STAGE_QUEUED, trace_kbd, 8,
                                     INPUT_TRACE_KIND_KEYBOARD);
            s_pt_last_sent.modifiers = next.modifiers;
            memcpy(s_pt_last_sent.keys, next.keys, HID_KEYS_MAX);
            s_usb_reports_queued++;
            return true;
        }
        if (next.consumer_usage != s_pt_last_sent.consumer_usage) {
            const uint8_t payload[2] = {(uint8_t)next.consumer_usage,
                                        (uint8_t)(next.consumer_usage >> 8)};
            if (!tud_hid_report(PT_REPORT_ID_CONSUMER, payload, sizeof(payload))) {
                s_usb_reports_busy++;
                return false;
            }
            input_trace_record_input(INPUT_TRACE_STAGE_QUEUED, payload, sizeof(payload),
                                     INPUT_TRACE_KIND_CONSUMER);
            s_pt_last_sent.consumer_usage = next.consumer_usage;
            s_usb_reports_queued++;
            return true;
        }
        if (next.mouse_buttons != s_pt_last_sent.mouse_buttons) {
            uint8_t payload[6];
            const hid_mouse_sent_t sent = hid_mouse_encode16(next.mouse_buttons,
                                                              s_pt_dx, s_pt_dy,
                                                              s_pt_wheel, payload);
            if (!tud_hid_report(PT_REPORT_ID_MOUSE, payload, sizeof(payload))) {
                s_usb_reports_busy++;
                return false;
            }
            input_trace_record_input(INPUT_TRACE_STAGE_QUEUED, payload, sizeof(payload),
                                     INPUT_TRACE_KIND_MOUSE);
            s_pt_last_sent.mouse_buttons = next.mouse_buttons;
            s_pt_dx -= sent.dx;
            s_pt_dy -= sent.dy;
            s_pt_wheel -= sent.wheel;
            s_usb_reports_queued++;
            return true;
        }
        hid_transition_queue_pop(&s_pt_queue, &next);
    }

    if (s_pt_dx || s_pt_dy || s_pt_wheel) {
        uint8_t payload[6];
        const hid_mouse_sent_t sent = hid_mouse_encode16(s_pt_last_sent.mouse_buttons,
                                                         s_pt_dx, s_pt_dy,
                                                         s_pt_wheel, payload);
        if (!tud_hid_report(PT_REPORT_ID_MOUSE, payload, sizeof(payload))) {
            s_usb_reports_busy++;
            return false;
        }
        input_trace_record_input(INPUT_TRACE_STAGE_QUEUED, payload, sizeof(payload),
                                 INPUT_TRACE_KIND_MOUSE);
        s_pt_dx -= sent.dx;
        s_pt_dy -= sent.dy;
        s_pt_wheel -= sent.wheel;
        s_usb_reports_queued++;
    }
    return true;
}

#endif /* CONFIG_APP_USB_PASSTHROUGH */

void usb_pad_get_stats(usb_pad_stats_t *out)
{
    if (!out) return;
    out->queued_reports = s_usb_reports_queued;
    out->busy_reports = s_usb_reports_busy;
    out->completed_reports = __atomic_load_n(&s_usb_reports_completed, __ATOMIC_RELAXED);
    out->failed_reports = __atomic_load_n(&s_usb_reports_failed, __ATOMIC_RELAXED);
    out->last_completion_interval_us =
        __atomic_load_n(&s_usb_completion_interval_us, __ATOMIC_RELAXED);
    out->max_completion_interval_us =
        __atomic_load_n(&s_usb_completion_max_us, __ATOMIC_RELAXED);
#if CONFIG_APP_USB_PASSTHROUGH
    out->transition_overflows = s_pt_queue.overflows;
    out->source_transition_overflows = input_state_transition_overflows();
    out->pending_transitions = s_pt_queue.count;
#else
    out->transition_overflows = 0;
    out->source_transition_overflows = 0;
    out->pending_transitions = 0;
#endif
    out->mounted = tud_mounted();
#if CONFIG_APP_USB_PASSTHROUGH
    out->passthrough = s_passthrough;
#else
    out->passthrough = false;
#endif
}

/* ----------------------------------------------------------------------- start */

esp_err_t usb_pad_start(void)
{
#if CONFIG_APP_USB_PROXY
    s_proxy_reports = xQueueCreate(16, sizeof(proxy_hid_report_t));
    s_proxy_get_done = xSemaphoreCreateBinary();
    s_proxy_get_mutex = xSemaphoreCreateMutex();
    if (!s_proxy_reports || !s_proxy_get_done || !s_proxy_get_mutex)
        return ESP_ERR_NO_MEM;
#endif
    esp_err_t err = install_identity(false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "USB Cyclone 2 profile up: VID 0x3537 PID 0x1053 rev 0x0352");
    ESP_LOGI(TAG, "  config descriptor %u B, report %u B on EP 0x%02x every %d ms (%d Hz)",
             (unsigned)sizeof(s_config_desc), XINPUT_IN_REPORT_LEN, XINPUT_EP_IN,
             CONFIG_APP_XINPUT_EP_INTERVAL_MS, 1000 / CONFIG_APP_XINPUT_EP_INTERVAL_MS);
#if CONFIG_APP_XINPUT_EP_INTERVAL_MS != 1
    ESP_LOGW(TAG, "  Cyclone 2 capture uses a 1 ms XInput IN interval; this build is configured for %d ms",
             CONFIG_APP_XINPUT_EP_INTERVAL_MS);
#endif
#if CONFIG_APP_USB_PASSTHROUGH
    ESP_LOGI(TAG, "  passthrough identity available: VID 0x303A PID 0x4004 (HID kbd+mouse), "
                  "hotkey Ctrl+Alt+0x%02x on the input chip",
             CONFIG_APP_PASSTHROUGH_KEYCODE);
#endif
    return ESP_OK;
}