/* USB host for keyboard and mouse, including descriptor-driven report-mode devices. */

#include "usb_hid_host.h"

#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "sdkconfig.h"
#include "usb/hid_host.h"
#include "usb/usb_host.h"

#include "hid_report_parser.h"
#include "hid_descriptor_validate.h"
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
#include "usb_identity.h"
#endif
#include "hid_input_merge.h"
#include "input_state.h"
#if CONFIG_APP_LINK_SENDER
#include "chip_link.h"
#endif

static const char *TAG = "usb_host";

#define USB_HID_MAX_IFACES 8

typedef struct {
    hid_host_device_handle_t handle;
    uint8_t proto;
    uint8_t modifiers;
    uint8_t keys[HID_KEYS_MAX];
    uint8_t mouse_buttons;
    uint16_t consumer_usage;
    bool has_consumer;
    bool has_keyboard;
    bool has_mouse;
    bool use_generic;
    bool parsed_layout;
    bool in_use;
    hid_report_layout_t layout;
} iface_t;

static iface_t s_ifaces[USB_HID_MAX_IFACES];
static int s_open_count;
static uint32_t s_total_reports;
static uint32_t s_unhandled_reports;
static uint32_t s_transfer_errors;
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
/* The native proxy supports up to two independently enumerated HID interfaces.
 * Every selected interface must pass the bounded report-descriptor validator. */
#define USB_PROXY_MAX_IFACES 2
static struct {
    bool active;
    uint8_t address, iface;
} s_proxy_sources[USB_PROXY_MAX_IFACES];
/* USB HID host returns actual enumerated strings as wchar_t.
 * Use strict ASCII instead of silently altering an unknown USB string. */
static bool proxy_copy_ascii(const wchar_t wide[HID_STR_DESC_MAX_LENGTH],
                             char dst[USB_IDENTITY_NAME_SIZE])
{
    for (unsigned i = 0; i < USB_IDENTITY_NAME_SIZE; ++i) {
        const unsigned long c = (unsigned long)wide[i];
        if (!c) { dst[i] = 0; return true; }
        if (c < 0x20 || c > 0x7e) return false;
        dst[i] = (char)c;
    }
    return false;
}
static void proxy_send_physical_identity(uint8_t slot, hid_host_device_handle_t dev,
                                         const hid_host_dev_params_t *p)
{
    hid_host_dev_info_t info = {0};
    if (hid_host_get_device_info(dev, &info) != ESP_OK) {
        ESP_LOGW(TAG, "physical identity not available at addr=%u", p->addr);
        return;
    }
    usb_physical_identity_t id = {
        .valid = true, .address = p->addr, .iface = p->iface_num,
        .vid = info.VID, .pid = info.PID,
        .sub_class = p->sub_class, .protocol = p->proto,
    };
    if (!proxy_copy_ascii(info.iManufacturer, id.manufacturer) ||
        !proxy_copy_ascii(info.iProduct, id.product) ||
        !proxy_copy_ascii(info.iSerialNumber, id.serial)) {
        ESP_LOGW(TAG, "non-ASCII physical USB strings; retaining bridge identity");
        return;
    }
    uint8_t bytes[USB_IDENTITY_WIRE_MAX] = {0};
    uint16_t len = 0;
    if (!usb_identity_encode(&id, bytes, &len) ||
        !chip_link_proxy_submit_identity(slot, p->addr, p->iface_num, bytes, len))
        ESP_LOGW(TAG, "physical identity metadata not staged; retaining bridge identity");
}
static int proxy_slot_for(uint8_t address, uint8_t iface)
{
    for (int i = 0; i < USB_PROXY_MAX_IFACES; ++i)
        if (s_proxy_sources[i].active &&
            s_proxy_sources[i].address == address &&
            s_proxy_sources[i].iface == iface) return i;
    return -1;
}
static bool proxy_select_iface(hid_host_device_handle_t handle,
                               const hid_host_dev_params_t *params)
{
    if (proxy_slot_for(params->addr, params->iface_num) >= 0) return true;
    int slot = -1;
    for (int i = 0; i < USB_PROXY_MAX_IFACES; ++i)
        if (!s_proxy_sources[i].active) { slot = i; break; }
    if (slot < 0) return false;
    size_t n = 0;
    const uint8_t *desc = hid_host_get_report_descriptor(handle, &n);
    if (!desc || n == 0 || n > 1022 ||
        hid_descriptor_validate(desc, n, 64) != HID_DESCRIPTOR_VALID)
        return false;
    /* Only boot interfaces implement SET_PROTOCOL; report-protocol-only
     * interfaces (including vendor HID) typically STALL that request. */
    if (params->sub_class == HID_SUBCLASS_BOOT_INTERFACE &&
        hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_REPORT) != ESP_OK)
        return false;
    if (chip_link_proxy_submit_descriptor((uint8_t)slot, params->addr,
                                          params->iface_num, desc, (uint16_t)n)) {
        s_proxy_sources[slot].active = true;
        s_proxy_sources[slot].address = params->addr;
        s_proxy_sources[slot].iface = params->iface_num;
        proxy_send_physical_identity((uint8_t)slot, handle, params);
        ESP_LOGI(TAG, "native proxy slot %d: addr=%u iface=%u report map=%u B",
                 slot, params->addr, params->iface_num, (unsigned)n);
        return true;
    }
    return false;
}
static void proxy_choose_survivor(void)
{
    for (int i = 0; i < USB_HID_MAX_IFACES; ++i) {
        iface_t *candidate = &s_ifaces[i];
        if (!candidate->in_use) continue;
        hid_host_dev_params_t params;
        if (hid_host_device_get_params(candidate->handle, &params) == ESP_OK)
            (void)proxy_select_iface(candidate->handle, &params);
    }
}
#endif


#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
typedef struct {
    uint8_t address, iface, report_type, report_id, len;
    uint8_t token;
    bool get_report;
    uint8_t payload[64];
} host_proxy_control_t;
static QueueHandle_t s_proxy_control_queue;
static uint32_t s_proxy_control_failures;
bool usb_hid_host_request_proxy_set_report(uint8_t address, uint8_t iface,
                                           uint8_t report_type, uint8_t report_id,
                                           const uint8_t *data, uint8_t len)
{
    if (!s_proxy_control_queue || !data || len == 0 || len > 64 ||
        (report_type != 2 && report_type != 3)) return false;
    host_proxy_control_t msg = {
        .address = address, .iface = iface,
        .report_type = report_type, .report_id = report_id, .len = len
    };
    memcpy(msg.payload, data, len);
    if (xQueueSend(s_proxy_control_queue, &msg, 0) != pdTRUE) {
        ++s_proxy_control_failures;
        return false;
    }
    return true;
}
bool usb_hid_host_request_proxy_get_report(uint8_t token, uint8_t address,
                                           uint8_t iface, uint8_t report_type,
                                           uint8_t report_id, uint8_t max_length)
{
    if (!s_proxy_control_queue || (report_type != 2 && report_type != 3) ||
        !max_length || max_length > 64) return false;
    host_proxy_control_t job = {
        .address = address, .iface = iface, .report_type = report_type,
        .report_id = report_id, .len = max_length, .token = token,
        .get_report = true
    };
    if (xQueueSend(s_proxy_control_queue, &job, 0) != pdTRUE) {
        ++s_proxy_control_failures;
        (void)chip_link_proxy_submit_get_reply(token, 1, NULL, 0);
        return false;
    }
    return true;
}
static void host_proxy_control_task(void *arg)
{
    (void)arg;
    host_proxy_control_t job;
    for (;;) {
        if (xQueueReceive(s_proxy_control_queue, &job, portMAX_DELAY) != pdTRUE)
            continue;
        bool matched = false;
        if (proxy_slot_for(job.address, job.iface) >= 0) {
            for (int i = 0; i < USB_HID_MAX_IFACES; ++i) {
                iface_t *device = &s_ifaces[i];
                if (!device->in_use) continue;
                hid_host_dev_params_t params;
                if (hid_host_device_get_params(device->handle, &params) != ESP_OK ||
                    params.addr != job.address || params.iface_num != job.iface)
                    continue;
                matched = true;
                if (job.get_report) {
                    uint8_t reply[64] = {0};
                    size_t length = job.len;
                    const esp_err_t err = hid_class_request_get_report(
                        device->handle, job.report_type, job.report_id, reply, &length);
                    if (err == ESP_OK && length > 0 && length <= sizeof(reply)) {
                        /* Physical USB HID reports carry ID as byte 0; TinyUSB's
                         * GET_REPORT callback expects only the body of that ID. */
                        const uint8_t skip = job.report_id && length > 1 &&
                                             reply[0] == job.report_id ? 1u : 0u;
                        if (!chip_link_proxy_submit_get_reply(job.token, 0,
                               reply + skip, (uint8_t)(length - skip)))
                            ++s_proxy_control_failures;
                    } else {
                        ++s_proxy_control_failures;
                        (void)chip_link_proxy_submit_get_reply(job.token, 1, NULL, 0);
                    }
                } else {
                    const esp_err_t err = hid_class_request_set_report(
                        device->handle, job.report_type, job.report_id,
                        job.payload, job.len);
                    if (err != ESP_OK) {
                        ++s_proxy_control_failures;
                        ESP_LOGW(TAG, "proxy SET_REPORT failed addr=%u iface=%u id=%u: %s",
                                 job.address, job.iface, job.report_id,
                                 esp_err_to_name(err));
                    }
                }
                break;
            }
        }
        if (!matched && job.get_report)
            (void)chip_link_proxy_submit_get_reply(job.token, 1, NULL, 0);
    }
}

#endif
#if CONFIG_APP_LINK_SENDER && CONFIG_APP_LINK_BACKCHANNEL
static QueueHandle_t s_keyboard_led_queue;
static void keyboard_led_task(void *arg)
{
    (void)arg;
    uint8_t leds;
    for (;;) {
        if (xQueueReceive(s_keyboard_led_queue, &leds, portMAX_DELAY) != pdTRUE)
            continue;
        /* Only boot-protocol keyboards have a guaranteed single-byte LED
         * output layout; report-protocol layouts require descriptor parsing. */
        for (int i = 0; i < USB_HID_MAX_IFACES; ++i) {
            iface_t *iface = &s_ifaces[i];
            if (!iface->in_use || !iface->has_keyboard || iface->use_generic)
                continue;
            uint8_t mask = leds;
            const esp_err_t err = hid_class_request_set_report(iface->handle,
                                          2 /* HID Output */, 0, &mask, sizeof(mask));
            if (err != ESP_OK)
                ESP_LOGW(TAG, "boot keyboard LED forwarding failed: %s",
                         esp_err_to_name(err));
        }
    }
}
void usb_hid_host_request_keyboard_leds(uint8_t leds)
{
    if (s_keyboard_led_queue) {
        const uint8_t next = leds & 0x1fu;
        (void)xQueueOverwrite(s_keyboard_led_queue, &next);
    }
}
#endif

static iface_t *find_iface(hid_host_device_handle_t handle)
{
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        if (s_ifaces[i].in_use && s_ifaces[i].handle == handle) {
            return &s_ifaces[i];
        }
    }
    return NULL;
}

static iface_t *alloc_iface(hid_host_device_handle_t handle, uint8_t proto)
{
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        if (!s_ifaces[i].in_use) {
            memset(&s_ifaces[i], 0, sizeof(s_ifaces[i]));
            s_ifaces[i].in_use = true;
            s_ifaces[i].handle = handle;
            s_ifaces[i].proto = proto;
            __atomic_fetch_add(&s_open_count, 1, __ATOMIC_RELAXED);
            return &s_ifaces[i];
        }
    }
    return NULL;
}

static void free_iface(iface_t *iface)
{
    if (iface && iface->in_use) {
        memset(iface, 0, sizeof(*iface));
        __atomic_fetch_sub(&s_open_count, 1, __ATOMIC_RELAXED);
    }
}

static int count_keyboard_ifaces(void)
{
    int n = 0;
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        n += s_ifaces[i].in_use && s_ifaces[i].has_keyboard;
    }
    return n;
}

static int count_consumer_ifaces(void)
{
    int n = 0;
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        n += s_ifaces[i].in_use && s_ifaces[i].has_consumer;
    }
    return n;
}

static int count_mouse_ifaces(void)
{
    int n = 0;
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        n += s_ifaces[i].in_use && s_ifaces[i].has_mouse;
    }
    return n;
}

int usb_hid_host_device_count(void)
{
    return __atomic_load_n(&s_open_count, __ATOMIC_RELAXED);
}

void usb_hid_host_get_stats(usb_hid_host_stats_t *out)
{
    if (!out) return;
    out->reports = __atomic_load_n(&s_total_reports, __ATOMIC_RELAXED);
    out->unhandled = __atomic_load_n(&s_unhandled_reports, __ATOMIC_RELAXED);
    out->transfer_errors = __atomic_load_n(&s_transfer_errors, __ATOMIC_RELAXED);
    const int n = usb_hid_host_device_count();
    out->interfaces = (uint8_t)(n < 0 ? 0 : (n > 255 ? 255 : n));
}

/* Each interface owns its state; disconnecting one source never releases another. */
static void merge_physical_sources(hid_merge_result_t *merged)
{
    hid_merge_source_t sources[USB_HID_MAX_IFACES] = {0};
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        const iface_t *iface = &s_ifaces[i];
        sources[i].active = iface->in_use;
        sources[i].keyboard_present = iface->has_keyboard;
        sources[i].mouse_present = iface->has_mouse;
        sources[i].modifiers = iface->modifiers;
        memcpy(sources[i].keys, iface->keys, HID_KEYS_MAX);
        sources[i].mouse_buttons = iface->mouse_buttons;
    }
    hid_merge_sources(sources, USB_HID_MAX_IFACES, merged);
}
static void publish_keyboard_aggregate(void)
{
    hid_merge_result_t merged;
    merge_physical_sources(&merged);
    input_state_set_keyboard(merged.modifiers, merged.keys);
#if CONFIG_APP_LINK_SENDER
    chip_link_send_keyboard(merged.modifiers, merged.keys);
#endif
    if (merged.key_limit_reached) {
        static int64_t last_warn_us;
        int64_t now = esp_timer_get_time();
        if (now - last_warn_us > 1000000) {
            last_warn_us = now;
            ESP_LOGW(TAG, "more than six unique physical keys; boot output is limited");
        }
    }
}
/* Only a real USB media-key report changes this state. No synthetic action source. */
static void publish_consumer_aggregate(void)
{
    uint16_t usage = 0;
    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        if (s_ifaces[i].in_use && s_ifaces[i].has_consumer &&
            s_ifaces[i].consumer_usage) {
            usage = s_ifaces[i].consumer_usage;
            break;
        }
    }
    input_state_set_consumer(usage);
#if CONFIG_APP_LINK_SENDER
    chip_link_send_consumer(usage);
#endif
}

static uint8_t aggregate_mouse_buttons(void)
{
    hid_merge_result_t merged;
    merge_physical_sources(&merged);
    return merged.mouse_buttons;
}

#if CONFIG_APP_USB_PASSTHROUGH && CONFIG_APP_LINK_SENDER
static bool aggregate_passthrough_hotkey_down(void)
{
    uint8_t modifiers = 0;
    bool key_down = false;

    for (int i = 0; i < USB_HID_MAX_IFACES; i++) {
        const iface_t *it = &s_ifaces[i];
        if (!it->in_use || !it->has_keyboard) {
            continue;
        }
        modifiers |= it->modifiers;
        for (int k = 0; k < HID_KEYS_MAX; k++) {
            key_down |= it->keys[k] == CONFIG_APP_PASSTHROUGH_KEYCODE;
        }
    }

    return (modifiers & 0x11) && (modifiers & 0x44) && key_down;
}

static bool service_hotkey(void)
{
    static bool was_down;
    const bool combo = aggregate_passthrough_hotkey_down();

    if (combo && !was_down) {
        const bool pt = !chip_link_mode_is_passthrough();
        chip_link_set_mode(pt);
        ESP_LOGI(TAG, "hotkey: pad chip -> %s",
                 pt ? "PASSTHROUGH (keyboard + mouse)" : "GAMEPAD");
    }
    was_down = combo;

    if (combo) {
        /* Consume the combination for its entire held lifetime. This also prevents key-repeat
         * reports or a second keyboard interface from leaking/retriggering the hotkey. */
        uint8_t neutral[HID_KEYS_MAX] = {0};
        input_state_set_keyboard(0, neutral);
        chip_link_send_keyboard(0, neutral);
        return true;
    }
    return false;
}
#else
static bool service_hotkey(void)
{
    return false;
}
#endif

static void publish_keyboard_report(iface_t *iface, uint8_t modifiers,
                                    uint8_t keys[HID_KEYS_MAX])
{
    if (!iface) return;
    iface->modifiers = modifiers;
    memcpy(iface->keys, keys, HID_KEYS_MAX);
    if (!service_hotkey()) {
        publish_keyboard_aggregate();
    }
}

static bool handle_boot_keyboard(iface_t *iface, const uint8_t *data, size_t len)
{
    if (!iface) return false;
    uint8_t modifiers = 0;
    uint8_t keys[HID_KEYS_MAX];
    if (!hid_report_decode_boot_keyboard(data, len, &modifiers, keys)) {
        return false; /* Leave the previous held state untouched on invalid frames. */
    }
    publish_keyboard_report(iface, modifiers, keys);
    return true;
}

static void publish_mouse_report(iface_t *iface, uint8_t buttons, int32_t dx, int32_t dy,
                                 int32_t wheel)
{
    if (!iface) return;
    iface->mouse_buttons = buttons;
    const uint8_t aggregate = aggregate_mouse_buttons();
    input_state_accum_mouse(aggregate, dx, dy, wheel);
#if CONFIG_APP_LINK_SENDER
    chip_link_send_mouse(aggregate, dx, dy, wheel);
#endif
}

static void handle_boot_mouse(iface_t *iface, const uint8_t *data, size_t len)
{
    if (!iface || len < 3) return;

    int32_t dx, dy, wheel = 0;
    if (len >= 5 && len != 4) {
        dx = (int16_t)((uint16_t)data[1] | ((uint16_t)data[2] << 8));
        dy = (int16_t)((uint16_t)data[3] | ((uint16_t)data[4] << 8));
        if (len >= 6) wheel = (int8_t)data[5];
    } else {
        dx = (int8_t)data[1];
        dy = (int8_t)data[2];
        if (len >= 4) wheel = (int8_t)data[3];
    }
    publish_mouse_report(iface, data[0], dx, dy, wheel);
}

static bool handle_generic_report(iface_t *iface, const uint8_t *data, size_t len)
{
    if (!iface || !iface->parsed_layout) return false;
    bool decoded = false;

    if (iface->has_keyboard) {
        uint8_t modifiers = 0;
        uint8_t keys[HID_KEYS_MAX] = {0};
        if (hid_report_decode_keyboard(&iface->layout, data, len, &modifiers, keys)) {
            publish_keyboard_report(iface, modifiers, keys);
            decoded = true;
        }
    }

    if (iface->has_consumer) {
        uint16_t usage = 0;
        if (hid_report_decode_consumer(&iface->layout, data, len, &usage)) {
            iface->consumer_usage = usage;
            publish_consumer_aggregate();
            decoded = true;
        }
    }

    if (iface->has_mouse) {
        uint8_t buttons = 0;
        int32_t dx = 0, dy = 0, wheel = 0;
        if (hid_report_decode_mouse(&iface->layout, data, len, &buttons, &dx, &dy, &wheel)) {
            publish_mouse_report(iface, buttons, dx, dy, wheel);
            decoded = true;
        }
    }
    return decoded;
}

static void refresh_presence(void)
{
    const bool keyboard = count_keyboard_ifaces() > 0;
    const bool mouse = count_mouse_ifaces() > 0;
    input_state_set_keyboard_present(keyboard || count_consumer_ifaces() > 0);
    input_state_set_mouse_present(mouse);
#if CONFIG_APP_LINK_SENDER
    chip_link_set_presence(mouse, keyboard || count_consumer_ifaces() > 0);
#endif
}

/* ------------------------------------------------------------------- callbacks */

static void iface_event_cb(hid_host_device_handle_t dev, const hid_host_interface_event_t event,
                           void *arg)
{
    (void)arg;
    hid_host_dev_params_t params;
    if (hid_host_device_get_params(dev, &params) != ESP_OK) return;

    iface_t *iface = find_iface(dev);

    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT: {
        if (!iface) return;
        uint8_t data[128];
        size_t len = 0;
        if (hid_host_device_get_raw_input_report_data(dev, data, sizeof(data), &len) != ESP_OK) {
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
            if (proxy_slot_for(params.addr, params.iface_num) >= 0 &&
                chip_link_mode_is_passthrough())
                chip_link_proxy_fail_safe();
#endif
            return;
        }

        __atomic_fetch_add(&s_total_reports, 1, __ATOMIC_RELAXED);
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
        if (proxy_slot_for(params.addr, params.iface_num) >= 0 &&
            chip_link_mode_is_passthrough()) {
            /* Raw report data, before keyboard/mouse normalization.
             * Explicitly limited to a Full-Speed HID interrupt packet. */
            if (len > 64 || !chip_link_proxy_submit_raw(
                    params.addr, params.iface_num, data, (uint8_t)len)) {
                chip_link_proxy_fail_safe();
                ESP_LOGE(TAG, "raw proxy report lost addr=%u iface=%u len=%u; forcing fallback",
                         params.addr, params.iface_num, (unsigned)len);
            }
        }
#endif
        bool decoded = false;
        if (iface->use_generic) {
            decoded = handle_generic_report(iface, data, len);
        } else if (params.proto == HID_PROTOCOL_KEYBOARD) {
            decoded = handle_boot_keyboard(iface, data, len);
        } else if (params.proto == HID_PROTOCOL_MOUSE) {
            handle_boot_mouse(iface, data, len);
            decoded = len >= 3;
        } else {
            decoded = handle_generic_report(iface, data, len);
        }

        if (!decoded) {
            __atomic_fetch_add(&s_unhandled_reports, 1, __ATOMIC_RELAXED);
        }
        static int64_t last_log_us;
        const int64_t now = esp_timer_get_time();
        if (now - last_log_us > 1000000) {
            last_log_us = now;
            ESP_LOGI(TAG, "%s report len=%u [%02x %02x %02x %02x]",
                     decoded ? (iface->use_generic ? "HID*" :
                         (params.proto == HID_PROTOCOL_KEYBOARD ? "KBD" : "MOU")) : "HID?",
                     (unsigned)len, len > 0 ? data[0] : 0, len > 1 ? data[1] : 0,
                     len > 2 ? data[2] : 0, len > 3 ? data[3] : 0);
        }
        break;
    }

    case HID_HOST_INTERFACE_EVENT_DISCONNECTED: {
        const bool had_keyboard = iface && iface->has_keyboard;
        const bool had_mouse = iface && iface->has_mouse;
        const bool had_consumer = iface && iface->has_consumer;
        ESP_LOGW(TAG, "HID disconnected (addr %u iface %u keyboard=%d mouse=%d)",
                 params.addr, params.iface_num, had_keyboard, had_mouse);
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
        const int slot = proxy_slot_for(params.addr, params.iface_num);
        const bool selected = slot >= 0;
        if (selected) {
            chip_link_proxy_submit_detach((uint8_t)slot, params.addr, params.iface_num);
            s_proxy_sources[slot].active = false;
        }
#endif
        free_iface(iface);
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
        if (selected) proxy_choose_survivor();
#endif

        if (had_keyboard && !service_hotkey()) {
            /* A detached boot keyboard must not clear the media state of a separate
             * surviving physical Consumer Control interface. */
            if (count_keyboard_ifaces() == 0 && count_consumer_ifaces() == 0)
                input_state_set_keyboard_present(false);
            else publish_keyboard_aggregate();
        }
        if (had_consumer) {
            publish_consumer_aggregate();
        }
        if (had_mouse) {
            if (count_mouse_ifaces() == 0) input_state_set_mouse_present(false);
            else input_state_accum_mouse(aggregate_mouse_buttons(), 0, 0, 0);
        }
        if (had_keyboard || had_consumer) {
            if (count_keyboard_ifaces() == 0 && count_consumer_ifaces() == 0)
                input_state_set_keyboard_present(false);
        }
#if CONFIG_APP_LINK_SENDER
        chip_link_set_presence(count_mouse_ifaces() > 0,
                               count_keyboard_ifaces() > 0 || count_consumer_ifaces() > 0);
#endif
        hid_host_device_close(dev);
        break;
    }

    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:
        __atomic_fetch_add(&s_transfer_errors, 1, __ATOMIC_RELAXED);
        ESP_LOGW(TAG, "transfer error on addr %u iface %u", params.addr, params.iface_num);
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
        if (proxy_slot_for(params.addr, params.iface_num) >= 0 &&
            chip_link_mode_is_passthrough())
            chip_link_proxy_fail_safe();
#endif
        break;

    default:
        break;
    }
}

static void driver_event_cb(hid_host_device_handle_t dev, const hid_host_driver_event_t event,
                            void *arg)
{
    (void)arg;
    if (event != HID_HOST_DRIVER_EVENT_CONNECTED) return;

    hid_host_dev_params_t params;
    if (hid_host_device_get_params(dev, &params) != ESP_OK) return;

    ESP_LOGI(TAG, "HID connected: addr %u iface %u sub_class %u proto %u", params.addr,
             params.iface_num, params.sub_class, params.proto);

    const hid_host_device_config_t dev_cfg = {
        .callback = iface_event_cb,
        .callback_arg = NULL,
    };
    esp_err_t err = hid_host_device_open(dev, &dev_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "hid_host_device_open failed: %s", esp_err_to_name(err));
        return;
    }

    iface_t *iface = alloc_iface(dev, params.proto);
    if (!iface) {
        ESP_LOGW(TAG, "interface table full (%d) - closing addr %u iface %u",
                 USB_HID_MAX_IFACES, params.addr, params.iface_num);
        hid_host_device_close(dev);
        return;
    }

    iface->has_keyboard = params.proto == HID_PROTOCOL_KEYBOARD;
    iface->has_mouse = params.proto == HID_PROTOCOL_MOUSE;

    size_t desc_len = 0;
    uint8_t *report_desc = hid_host_get_report_descriptor(dev, &desc_len);
    const hid_descriptor_status_t descriptor_status =
        hid_descriptor_validate(report_desc, desc_len, 128);
    if (report_desc && descriptor_status != HID_DESCRIPTOR_VALID) {
        ESP_LOGW(TAG, "  report descriptor not supported: %s (%u bytes)",
                 hid_descriptor_status_name(descriptor_status), (unsigned)desc_len);
    }
    if (descriptor_status == HID_DESCRIPTOR_VALID &&
        hid_report_layout_parse(report_desc, desc_len, &iface->layout)) {
        iface->parsed_layout = true;
        iface->has_keyboard |= iface->layout.keyboard_count > 0;
        iface->has_mouse |= iface->layout.mouse_count > 0;
        iface->has_consumer = iface->layout.consumer_count > 0;
        ESP_LOGI(TAG, "  parsed report descriptor: %u B, keyboard reports=%u mouse reports=%u",
                 (unsigned)desc_len, iface->layout.keyboard_count, iface->layout.mouse_count);
    }

    /* A valid but application-unknown HID report map is still eligible for
     * the dedicated raw-report proxy backend. It must not be discarded merely
     * because the generic KBM parser doesn't understand its usage pages. */
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
    const bool proxy_candidate = descriptor_status == HID_DESCRIPTOR_VALID &&
                                 desc_len <= 1022;
#else
    const bool proxy_candidate = false;
#endif
    if (!iface->has_keyboard && !iface->has_mouse && !iface->has_consumer &&
        !proxy_candidate) {
        ESP_LOGI(TAG, "  interface has no supported HID inputs - ignoring");
        free_iface(iface);
        hid_host_device_close(dev);
        return;
    }

    /* A keyboard combining normal and media reports requires report protocol;
     * forcing boot mode would discard the Consumer Control report IDs. */
    iface->use_generic = params.sub_class != HID_SUBCLASS_BOOT_INTERFACE ||
                         iface->has_consumer ||
                         (params.proto != HID_PROTOCOL_KEYBOARD &&
                          params.proto != HID_PROTOCOL_MOUSE);
    if (!iface->use_generic) {
        err = hid_class_request_set_protocol(dev, HID_REPORT_PROTOCOL_BOOT);
        if (err != ESP_OK) {
            iface->use_generic = iface->parsed_layout;
            ESP_LOGW(TAG, "SET_PROTOCOL(boot) failed: %s - %s",
                     esp_err_to_name(err),
                     iface->use_generic ? "using report descriptor" : "boot fallback remains");
        }
    }

#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
    if (proxy_candidate && proxy_select_iface(dev, &params)) {
        /* Raw proxy receives the full report layout. Generic parsing remains
         * available only for usages it can actually decode. */
        iface->use_generic = true;
    }
#endif

    err = hid_host_device_start(dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "hid_host_device_start failed: %s", esp_err_to_name(err));
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
        const int slot = proxy_slot_for(params.addr, params.iface_num);
        if (slot >= 0) {
            chip_link_proxy_submit_detach((uint8_t)slot, params.addr, params.iface_num);
            s_proxy_sources[slot].active = false;
        }
#endif
        free_iface(iface);
        hid_host_device_close(dev);
        return;
    }

    refresh_presence();
}

/* ------------------------------------------------------------------------ start */

static void usb_events_task(void *arg)
{
    (void)arg;
    while (true) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

esp_err_t usb_hid_host_start(void)
{
    const usb_host_config_t host_cfg = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    esp_err_t err = usb_host_install(&host_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_install failed: %s", esp_err_to_name(err));
        return err;
    }

    if (xTaskCreate(usb_events_task, "usb_events", 4096, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    const hid_host_driver_config_t hid_cfg = {
        .create_background_task = true,
        .task_priority = 5,
        .stack_size = 4096,
        .core_id = tskNO_AFFINITY,
        .callback = driver_event_cb,
        .callback_arg = NULL,
    };
    err = hid_host_install(&hid_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "hid_host_install failed: %s", esp_err_to_name(err));
        return err;
    }

#if CONFIG_APP_LINK_SENDER && CONFIG_APP_LINK_BACKCHANNEL
    s_keyboard_led_queue = xQueueCreate(1, sizeof(uint8_t));
    if (!s_keyboard_led_queue ||
        xTaskCreate(keyboard_led_task, "keyboard_led", 3072, NULL, 4, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
#endif
#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
    s_proxy_control_queue = xQueueCreate(8, sizeof(host_proxy_control_t));
    if (!s_proxy_control_queue ||
        xTaskCreate(host_proxy_control_task, "proxy_hid_control", 4096,
                    NULL, 4, NULL) != pdPASS) return ESP_ERR_NO_MEM;
#endif
    ESP_LOGI(TAG, "USB host up, waiting for keyboard/mouse HID interfaces");
#if CONFIG_USB_HOST_HUBS_SUPPORTED
    ESP_LOGI(TAG, "  external hubs: supported%s",
             CONFIG_USB_HOST_HUB_MULTI_LEVEL ? " (multi-level)" : " (single)");
#else
    ESP_LOGW(TAG, "  external hubs: NOT enabled - only one device can be attached directly");
#endif
    return ESP_OK;
}
