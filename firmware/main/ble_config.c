#include "ble_config.h"

#include <string.h>

#include "sdkconfig.h"
#include "ble_stack.h"
#if CONFIG_APP_OTA_DELIVERY
#include "ota_ble.h"
#endif
#if !CONFIG_APP_LINK_DISABLED
#include "chip_link.h"
#endif
#if CONFIG_APP_USB_PAD
#include "usb_pad.h"
#endif
#include "bridge_profile.h"
#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
#include "input_trace.h"
#include "diagnostic_timeline.h"
#endif
#include "esp_app_desc.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"

static const char *TAG = "ble_config";

/*
 * f3641400-00b0-4240-ba50-05ca45bf8abc  service
 * f3641401-...                           device/info
 * f3641402-...                           selected profile tuning
 * f3641403-...                           selected profile bindings
 * f3641404-...                           control commands
 * f3641405-...                           live telemetry
 *
 * BLE_UUID128_INIT takes the UUID bytes least-significant first.
 */
static ble_uuid128_t s_service_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x00, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_info_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x01, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_settings_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x02, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_bindings_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x03, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_control_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x04, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_telemetry_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x05, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_motion_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x06, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_variation_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x07, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_radial_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x08, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_diagnostics_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x09, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_host_diag_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x0a, 0x14, 0x64, 0xf3);

static ble_uuid128_t s_ota_control_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x11, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_ota_data_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x12, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_physical_identity_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x16, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_native_proxy_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x10, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_trace_control_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x0e, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_timeline_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x15, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_trace_record_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x0f, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_transition_diag_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x0d, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_action_timing_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x0c, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_usb_completions_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x14, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_native_axes_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x13, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_action_keys_v2_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x17, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_action_loader_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x19, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_action_extra_timing_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x18, 0x14, 0x64, 0xf3);
static ble_uuid128_t s_action_keys_uuid = BLE_UUID128_INIT(
    0xbc, 0x8a, 0xbf, 0x45, 0xca, 0x05, 0x50, 0xba,
    0x40, 0x42, 0xb0, 0x00, 0x0b, 0x14, 0x64, 0xf3);

enum {
    CTRL_SELECT_EDIT = 0x01,
    CTRL_ACTIVATE = 0x02,
    CTRL_SAVE_ALL = 0x03,
    CTRL_RESET_EDIT = 0x04,
    CTRL_RESET_ALL = 0x05,
};

#define INFO_LEN      20
#define SETTINGS_LEN  20
#define BINDINGS_LEN  15
#define MOTION_LEN    11
#define VARIATION_LEN  9
#define RADIAL_LEN      9
#define TELEMETRY_LEN 16
#define DIAGNOSTICS_LEN 20 /* Fits default BLE ATT 23-byte MTU without fragmentation. */

static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_telemetry_handle;
static bool s_telemetry_subscribed;
static bool s_dirty;
static uint8_t s_edit_profile = 1;

static ble_config_telemetry_t s_telemetry;
static portMUX_TYPE s_telemetry_mux = portMUX_INITIALIZER_UNLOCKED;

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int append_flat(struct os_mbuf *om, const void *data, uint16_t len)
{
    return os_mbuf_append(om, data, len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int copy_write(struct ble_gatt_access_ctxt *ctxt, uint8_t *out, uint16_t expected)
{
    const uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len != expected) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (os_mbuf_copydata(ctxt->om, 0, len, out) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    return 0;
}

static void encode_info(uint8_t out[INFO_LEN])
{
    memset(out, 0, INFO_LEN);
    out[0] = BLE_CONFIG_PROTOCOL_VERSION;
    out[1] = BRIDGE_PROFILE_COUNT;
    out[2] = bridge_profile_active_index();
    out[3] = s_edit_profile;
    out[4] = (s_dirty ? 0x01u : 0u) | 0x02u; /* bit1: telemetry supported */
    out[5] = CONFIG_APP_BLE_CONFIG_TELEMETRY_HZ;
    put_u16(&out[6], BRIDGE_PROFILE_VERSION);

    const esp_app_desc_t *app = esp_app_get_description();
    if (app) {
        size_t n = strnlen(app->version, INFO_LEN - 8);
        memcpy(&out[8], app->version, n);
    }
}

static void encode_settings(uint8_t index, const bridge_profile_t *p,
                            uint8_t out[SETTINGS_LEN])
{
    memset(out, 0, SETTINGS_LEN);
    out[0] = index;
    out[1] = p->wasd_smoothing ? 0x01u : 0u;
    put_u16(&out[2], p->wasd_attack_ms);
    put_u16(&out[4], p->wasd_release_ms);
    out[6] = p->walk_percent;
    put_u16(&out[7], p->mouse_scale_div);
    put_u16(&out[9], p->mouse_smoothing_ms);
    out[11] = p->mouse_curve_strength;
    out[12] = p->ads_percent;
    put_u16(&out[13], p->ads_blend_ms);
    out[15] = p->wheel_up_button;
    out[16] = p->wheel_down_button;
    put_u16(&out[17], p->wheel_pulse_ms);
}

static esp_err_t decode_settings(const uint8_t in[SETTINGS_LEN])
{
    const uint8_t index = in[0];
    bridge_profile_t p;
    esp_err_t err = bridge_profile_get(index, &p);
    if (err != ESP_OK) {
        return err;
    }

    p.wasd_smoothing = (in[1] & 0x01u) != 0;
    p.wasd_attack_ms = get_u16(&in[2]);
    p.wasd_release_ms = get_u16(&in[4]);
    p.walk_percent = in[6];
    p.mouse_scale_div = get_u16(&in[7]);
    p.mouse_smoothing_ms = get_u16(&in[9]);
    p.mouse_curve_strength = in[11];
    p.ads_percent = in[12];
    p.ads_blend_ms = get_u16(&in[13]);
    p.wheel_up_button = in[15];
    p.wheel_down_button = in[16];
    p.wheel_pulse_ms = get_u16(&in[17]);

    err = bridge_profile_set(index, &p);
    if (err == ESP_OK) {
        s_edit_profile = index;
        s_dirty = true;
    }
    return err;
}

static void encode_bindings(uint8_t index, const bridge_profile_t *p,
                            uint8_t out[BINDINGS_LEN])
{
    out[0] = index;
    for (uint8_t i = 0; i < BRIDGE_BINDING_COUNT; i++) {
        out[i + 1] = p->bindings[i].target_button;
    }
}

static esp_err_t decode_bindings(const uint8_t in[BINDINGS_LEN])
{
    const uint8_t index = in[0];
    bridge_profile_t p;
    esp_err_t err = bridge_profile_get(index, &p);
    if (err != ESP_OK) {
        return err;
    }

    for (uint8_t i = 0; i < BRIDGE_BINDING_COUNT; i++) {
        p.bindings[i].target_button = in[i + 1];
    }

    err = bridge_profile_set(index, &p);
    if (err == ESP_OK) {
        s_edit_profile = index;
        s_dirty = true;
    }
    return err;
}

/* Motion tuning is separate from the original 20-byte settings characteristic,
 * preserving the old wire format for existing clients and ATT's default MTU. */
static void encode_motion(uint8_t index, const bridge_profile_t *p,
                          uint8_t out[MOTION_LEN])
{
    out[0] = index;
    out[1] = p->wasd_model;
    put_u16(&out[2], p->wasd_turn_ms);
    out[4] = p->wasd_ease_percent;
    put_u16(&out[5], p->wasd_rotation_dps);
    put_u16(&out[7], p->wasd_spring_response_ms);
    put_u16(&out[9], p->wasd_radial_speed_x100);
}

static esp_err_t decode_motion(const uint8_t in[MOTION_LEN])
{
    const uint8_t index = in[0];
    bridge_profile_t p;
    esp_err_t err = bridge_profile_get(index, &p);
    if (err != ESP_OK) return err;

    p.wasd_model = in[1];
    p.wasd_turn_ms = get_u16(&in[2]);
    p.wasd_ease_percent = in[4];
    p.wasd_rotation_dps = get_u16(&in[5]);
    p.wasd_spring_response_ms = get_u16(&in[7]);
    p.wasd_radial_speed_x100 = get_u16(&in[9]);

    err = bridge_profile_set(index, &p);
    if (err == ESP_OK) {
        s_edit_profile = index;
        s_dirty = true;
    }
    return err;
}

static int motion_access(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_profile_t p;
        if (bridge_profile_get(s_edit_profile, &p) != ESP_OK) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        uint8_t data[MOTION_LEN];
        encode_motion(s_edit_profile, &p, data);
        return append_flat(ctxt->om, data, sizeof(data));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[MOTION_LEN];
        int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) return rc;
        return decode_motion(data) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static void encode_variation(uint8_t index, const bridge_profile_t *p,
                             uint8_t out[VARIATION_LEN])
{
    out[0] = index;
    put_u16(&out[1], p->wasd_opening_variation_x100);
    put_u16(&out[3], p->wasd_settle_ms);
    put_u16(&out[5], p->wasd_held_drift_x100);
    put_u16(&out[7], p->wasd_variation_pace_ms);
}

static esp_err_t decode_variation(const uint8_t in[VARIATION_LEN])
{
    const uint8_t index = in[0];
    bridge_profile_t p;
    esp_err_t err = bridge_profile_get(index, &p);
    if (err != ESP_OK) return err;

    p.wasd_opening_variation_x100 = get_u16(&in[1]);
    p.wasd_settle_ms = get_u16(&in[3]);
    p.wasd_held_drift_x100 = get_u16(&in[5]);
    p.wasd_variation_pace_ms = get_u16(&in[7]);

    err = bridge_profile_set(index, &p);
    if (err == ESP_OK) {
        s_edit_profile = index;
        s_dirty = true;
    }
    return err;
}

static int variation_access(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_profile_t p;
        if (bridge_profile_get(s_edit_profile, &p) != ESP_OK) return BLE_ATT_ERR_UNLIKELY;
        uint8_t data[VARIATION_LEN];
        encode_variation(s_edit_profile, &p, data);
        return append_flat(ctxt->om, data, sizeof(data));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[VARIATION_LEN];
        int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) return rc;
        return decode_variation(data) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static void encode_radial(uint8_t index, const bridge_profile_t *p,
                          uint8_t out[RADIAL_LEN])
{
    out[0] = index;
    out[1] = p->wasd_normal_min_percent;
    out[2] = p->wasd_normal_max_percent;
    out[3] = p->wasd_walk_min_percent;
    out[4] = p->wasd_walk_max_percent;
    put_u16(&out[5], p->wasd_held_radius_drift_x100);
    put_u16(&out[7], p->wasd_radius_variation_pace_ms);
}

static esp_err_t decode_radial(const uint8_t in[RADIAL_LEN])
{
    const uint8_t index = in[0];
    bridge_profile_t p;
    esp_err_t err = bridge_profile_get(index, &p);
    if (err != ESP_OK) return err;

    p.wasd_normal_min_percent = in[1];
    p.wasd_normal_max_percent = in[2];
    p.wasd_walk_min_percent = in[3];
    p.wasd_walk_max_percent = in[4];
    p.wasd_held_radius_drift_x100 = get_u16(&in[5]);
    p.wasd_radius_variation_pace_ms = get_u16(&in[7]);

    err = bridge_profile_set(index, &p);
    if (err == ESP_OK) {
        s_edit_profile = index;
        s_dirty = true;
    }
    return err;
}

static int radial_access(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_profile_t p;
        if (bridge_profile_get(s_edit_profile, &p) != ESP_OK) return BLE_ATT_ERR_UNLIKELY;
        uint8_t data[RADIAL_LEN];
        encode_radial(s_edit_profile, &p, data);
        return append_flat(ctxt->om, data, sizeof(data));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[RADIAL_LEN];
        int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) return rc;
        return decode_radial(data) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static int info_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    uint8_t data[INFO_LEN];
    encode_info(data);
    return append_flat(ctxt->om, data, sizeof(data));
}

static int settings_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_profile_t p;
        if (bridge_profile_get(s_edit_profile, &p) != ESP_OK) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        uint8_t data[SETTINGS_LEN];
        encode_settings(s_edit_profile, &p, data);
        return append_flat(ctxt->om, data, sizeof(data));
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[SETTINGS_LEN];
        int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) {
            return rc;
        }
        return decode_settings(data) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static int bindings_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_profile_t p;
        if (bridge_profile_get(s_edit_profile, &p) != ESP_OK) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        uint8_t data[BINDINGS_LEN];
        encode_bindings(s_edit_profile, &p, data);
        return append_flat(ctxt->om, data, sizeof(data));
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[BINDINGS_LEN];
        int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) {
            return rc;
        }
        return decode_bindings(data) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static int control_access(uint16_t conn_handle, uint16_t attr_handle,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    uint8_t data[2] = {0};
    const uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len < 1 || len > sizeof(data) ||
        os_mbuf_copydata(ctxt->om, 0, len, data) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    esp_err_t err = ESP_OK;
    switch (data[0]) {
    case CTRL_SELECT_EDIT:
        if (len != 2 || data[1] >= BRIDGE_PROFILE_COUNT) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        s_edit_profile = data[1];
        break;

    case CTRL_ACTIVATE:
        if (len != 2 || data[1] >= BRIDGE_PROFILE_COUNT) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        err = bridge_profile_set_active(data[1]);
        if (err == ESP_OK) {
            s_edit_profile = data[1];
        }
        break;

    case CTRL_SAVE_ALL:
        err = bridge_profiles_save();
        if (err == ESP_OK) {
            s_dirty = false;
            ESP_LOGI(TAG, "profiles saved to NVS");
        }
        break;

    case CTRL_RESET_EDIT:
        err = bridge_profile_reset_persist(s_edit_profile);
        if (err == ESP_OK) {
            /* Do not clear s_dirty: some other profile may have pending edits. */
            ESP_LOGI(TAG, "profile %u reset to defaults in NVS (other profiles untouched)",
                     (unsigned)s_edit_profile);
        }
        break;

    case CTRL_RESET_ALL:
        err = bridge_profiles_reset_all();
        if (err == ESP_OK) {
            err = bridge_profiles_save();
        }
        if (err == ESP_OK) {
            s_edit_profile = bridge_profile_active_index();
            s_dirty = false;
            ESP_LOGI(TAG, "all profiles reset to firmware defaults");
        }
        break;

    default:
        return BLE_ATT_ERR_UNLIKELY;
    }

    return err == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
}

static void telemetry_snapshot(ble_config_telemetry_t *out)
{
    taskENTER_CRITICAL(&s_telemetry_mux);
    *out = s_telemetry;
    taskEXIT_CRITICAL(&s_telemetry_mux);
}

static void encode_telemetry(uint8_t out[TELEMETRY_LEN])
{
    ble_config_telemetry_t t;
    telemetry_snapshot(&t);

    memset(out, 0, TELEMETRY_LEN);
    out[0] = BLE_CONFIG_PROTOCOL_VERSION;
    out[1] = bridge_profile_active_index();
    out[2] = (uint8_t)t.lx;
    out[3] = (uint8_t)t.ly;
    out[4] = (uint8_t)t.rx;
    out[5] = (uint8_t)t.ry;
    put_u16(&out[6], (uint16_t)t.raw_dx);
    put_u16(&out[8], (uint16_t)t.raw_dy);
    put_u16(&out[10], (uint16_t)t.ema_x);
    put_u16(&out[12], (uint16_t)t.ema_y);
    out[14] = t.ads_percent;
    out[15] = (t.saturated ? 0x01u : 0u) | (t.passthrough ? 0x02u : 0u);
}

static int telemetry_access(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    uint8_t data[TELEMETRY_LEN];
    encode_telemetry(data);
    return append_flat(ctxt->om, data, sizeof(data));
}

/* Binary diagnostics v1: flags, RX frames, CRC errors, sequence gaps,
 * peer timeouts (u16), queued USB reports (u16), and USB endpoint busy (u16).
 * This is read-only and deliberately does not expose input injection commands. */
static int diagnostics_access(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR)
        return BLE_ATT_ERR_UNLIKELY;

    uint8_t data[DIAGNOSTICS_LEN] = {0};
    data[0] = 1;
#if !CONFIG_APP_LINK_DISABLED
    chip_link_stats_t link;
    chip_link_get_stats(&link);
    data[1] |= 0x08u; /* inter-chip link configured */
    if (link.peer_alive) data[1] |= 0x01u;
    data[2] = (uint8_t)link.received_frames;
    data[3] = (uint8_t)(link.received_frames >> 8);
    data[4] = (uint8_t)(link.received_frames >> 16);
    data[5] = (uint8_t)(link.received_frames >> 24);
    data[6] = (uint8_t)link.crc_errors;
    data[7] = (uint8_t)(link.crc_errors >> 8);
    data[8] = (uint8_t)(link.crc_errors >> 16);
    data[9] = (uint8_t)(link.crc_errors >> 24);
    data[10] = (uint8_t)link.sequence_gaps;
    data[11] = (uint8_t)(link.sequence_gaps >> 8);
    data[12] = (uint8_t)(link.sequence_gaps >> 16);
    data[13] = (uint8_t)(link.sequence_gaps >> 24);
    const uint16_t timeouts = (uint16_t)(link.timeout_events > UINT16_MAX
                                         ? UINT16_MAX : link.timeout_events);
    put_u16(&data[14], timeouts);
#endif
#if CONFIG_APP_USB_PAD
    usb_pad_stats_t usb;
    usb_pad_get_stats(&usb);
    if (usb.passthrough) data[1] |= 0x02u;
    if (usb.mounted) data[1] |= 0x04u;
    const uint16_t queued = (uint16_t)(usb.queued_reports > UINT16_MAX
                                       ? UINT16_MAX : usb.queued_reports);
    const uint16_t busy = (uint16_t)(usb.busy_reports > UINT16_MAX
                                     ? UINT16_MAX : usb.busy_reports);
    put_u16(&data[16], queued);
    put_u16(&data[18], busy);
#endif
    return append_flat(ctxt->om, data, sizeof(data));
}

/* v1: flags and four little-endian u32 counters/intervals. */
static int usb_completions_access(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t packet[20] = {1};
#if CONFIG_APP_USB_PAD
    usb_pad_stats_t stats;
    usb_pad_get_stats(&stats);
    if (stats.mounted) packet[1] |= 1u;
    if (stats.passthrough) packet[1] |= 2u;
    uint32_t values[] = {
        stats.completed_reports, stats.failed_reports,
        stats.last_completion_interval_us, stats.max_completion_interval_us
    };
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            packet[4 + i * 4 + j] = (uint8_t)(values[i] >> (8 * j));
#endif
    return append_flat(ctxt->om, packet, sizeof(packet));
}

static int host_diag_access(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t data[12] = {0};
    data[0] = 1;
#if !CONFIG_APP_LINK_DISABLED
    chip_link_host_stats_t stats;
    chip_link_get_host_stats(&stats);
    if (stats.available) data[1] |= 1u;
    data[2] = stats.interfaces;
    put_u16(&data[4], stats.reports);
    put_u16(&data[6], stats.unhandled);
    put_u16(&data[8], stats.transfer_errors);
    put_u16(&data[10], stats.age_ms);
#endif
    return append_flat(ctxt->om, data, sizeof(data));
}


#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH && CONFIG_APP_NATIVE_MOVEMENT_ACTIONS
/* Legacy [v1, profile, enabled, 5 binds] stays compatible with old apps. */
static int actions_access(uint16_t conn_handle, uint16_t attr_handle,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_action_bindings_t map;
        if (bridge_action_bindings_get(s_edit_profile, &map) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        uint8_t data[8] = {1, s_edit_profile, map.enabled};
        memcpy(data + 3, map.bindings, 5);
        return append_flat(ctxt->om, data, sizeof(data));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[8];
        const int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) return rc;
        if (data[0] != 1 || data[1] != s_edit_profile) return BLE_ATT_ERR_UNLIKELY;
        bridge_action_bindings_t map;
        if (bridge_action_bindings_get(s_edit_profile, &map) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        map.enabled = data[2];
        memcpy(map.bindings, data + 3, 5);
        /* An old client can rebind a legacy action to a newer action's key.
         * Unbind only that conflicting new action instead of failing or
         * allowing two controls to consume the same physical input. */
        for (unsigned i = 5; i < BRIDGE_ACTION_COUNT; ++i)
            for (unsigned j = 0; j < 5; ++j)
                if (map.bindings[i] && map.bindings[i] == map.bindings[j])
                    map.bindings[i] = 0;
        if (bridge_action_bindings_set(s_edit_profile, &map) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

/* v2 binding characteristic, 16 bytes, fits default 20-byte ATT MTU. */
static int actions_v2_access(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_action_bindings_t map;
        if (bridge_action_bindings_get(s_edit_profile, &map) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        uint8_t data[3 + BRIDGE_ACTION_COUNT] = {2, s_edit_profile, map.enabled};
        memcpy(data + 3, map.bindings, BRIDGE_ACTION_COUNT);
        return append_flat(ctxt->om, data, sizeof(data));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t data[3 + BRIDGE_ACTION_COUNT];
        const int rc = copy_write(ctxt, data, sizeof(data));
        if (rc != 0) return rc;
        if (data[0] != 2 || data[1] != s_edit_profile) return BLE_ATT_ERR_UNLIKELY;
        bridge_action_bindings_t map = {.enabled = data[2]};
        memcpy(map.bindings, data + 3, BRIDGE_ACTION_COUNT);
        if (bridge_action_bindings_set(s_edit_profile, &map) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

/* v1 extra-timing packet: [1, profile, 8x LE16] (18 bytes). */
static int action_extra_timing_access(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_action_extra_timing_t t;
        if (bridge_action_extra_timing_get(s_edit_profile, &t) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        const uint16_t v[8] = {
            t.bridge_step_ms, t.yuki_step_ms, t.raf_step_ms,
            t.loot_cadence_ms, t.inspect_cadence_ms, t.finisher_hold_ms,
            t.armour_step_ms, t.utility_press_ms
        };
        uint8_t packet[18] = {1, s_edit_profile};
        for (unsigned i = 0; i < 8; ++i) put_u16(packet + 2 + 2 * i, v[i]);
        return append_flat(ctxt->om, packet, sizeof(packet));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t packet[18];
        const int rc = copy_write(ctxt, packet, sizeof(packet));
        if (rc != 0) return rc;
        if (packet[0] != 1 || packet[1] != s_edit_profile)
            return BLE_ATT_ERR_UNLIKELY;
        bridge_action_extra_timing_t t = {
            .bridge_step_ms = get_u16(packet + 2),
            .yuki_step_ms = get_u16(packet + 4),
            .raf_step_ms = get_u16(packet + 6),
            .loot_cadence_ms = get_u16(packet + 8),
            .inspect_cadence_ms = get_u16(packet + 10),
            .finisher_hold_ms = get_u16(packet + 12),
            .armour_step_ms = get_u16(packet + 14),
            .utility_press_ms = get_u16(packet + 16)
        };
        if (bridge_action_extra_timing_set(s_edit_profile, &t) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
/* v1 action-loader settings (11 bytes, default ATT MTU).
 * [version, profile, fps_LE16, jump_key, crouch_key,
 *  jump_ms, crouch_ms, strafe_chord, directions, socd_policy]. */
static int action_loader_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        native_action_loader_t s;
        if (bridge_action_loader_get(s_edit_profile, &s) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        uint8_t pkt[11] = {1, s_edit_profile};
        put_u16(pkt + 2, s.fps_target);
        pkt[4] = s.jump_key;
        pkt[5] = s.crouch_key;
        pkt[6] = s.jump_press_ms;
        pkt[7] = s.crouch_press_ms;
        pkt[8] = s.strafe_chord;
        pkt[9] = s.strafe_directions;
        pkt[10] = s.socd_policy;
        return append_flat(ctxt->om, pkt, sizeof(pkt));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t pkt[11];
        const int rc = copy_write(ctxt, pkt, sizeof(pkt));
        if (rc) return rc;
        if (pkt[0] != 1 || pkt[1] != s_edit_profile)
            return BLE_ATT_ERR_UNLIKELY;
        native_action_loader_t s = {
            .fps_target = get_u16(pkt + 2), .jump_key = pkt[4],
            .crouch_key = pkt[5], .jump_press_ms = pkt[6],
            .crouch_press_ms = pkt[7], .strafe_chord = pkt[8],
            .strafe_directions = pkt[9], .socd_policy = pkt[10]
        };
        if (bridge_action_loader_set(s_edit_profile, &s) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
#endif


#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH && CONFIG_APP_NATIVE_MOVEMENT_ACTIONS
/* Action timing [v1, profile, 8x uint16 LE] = 18 bytes (default ATT MTU).
 * Firmware validates every field, keeps it live in RAM, and persists on Save. */
static int action_timing_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_action_timing_t timing;
        if (bridge_action_timing_get(s_edit_profile, &timing) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        uint8_t packet[18] = {1, s_edit_profile};
        const uint16_t values[8] = {
            timing.tap_pulse_ms, timing.tap_duration_ms, timing.neo_step_ms,
            timing.bunny_period_ms, timing.bunny_down_ms,
            timing.super_stagger_ms, timing.super_hold_ms, timing.mantle_jump_gap_ms
        };
        for (int i = 0; i < 8; ++i) put_u16(packet + 2 + i * 2, values[i]);
        return append_flat(ctxt->om, packet, sizeof(packet));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t packet[18];
        const int rc = copy_write(ctxt, packet, sizeof(packet));
        if (rc != 0) return rc;
        if (packet[0] != 1 || packet[1] != s_edit_profile)
            return BLE_ATT_ERR_UNLIKELY;
        bridge_action_timing_t timing = {
            .tap_pulse_ms = get_u16(packet + 2),
            .tap_duration_ms = get_u16(packet + 4),
            .neo_step_ms = get_u16(packet + 6),
            .bunny_period_ms = get_u16(packet + 8),
            .bunny_down_ms = get_u16(packet + 10),
            .super_stagger_ms = get_u16(packet + 12),
            .super_hold_ms = get_u16(packet + 14),
            .mantle_jump_gap_ms = get_u16(packet + 16),
        };
        if (bridge_action_timing_set(s_edit_profile, &timing) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
#endif


#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
/* v1, edit profile, X percent LE16, Y percent LE16. */
static int native_axes_access(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        bridge_native_scale_t scale;
        if (bridge_native_scale_get(s_edit_profile, &scale) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        uint8_t packet[6] = {1, s_edit_profile};
        put_u16(packet + 2, scale.x_percent);
        put_u16(packet + 4, scale.y_percent);
        return append_flat(ctxt->om, packet, sizeof(packet));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t packet[6];
        const int rc = copy_write(ctxt, packet, sizeof(packet));
        if (rc) return rc;
        if (packet[0] != 1 || packet[1] != s_edit_profile)
            return BLE_ATT_ERR_UNLIKELY;
        bridge_native_scale_t scale = {
            .x_percent = get_u16(packet + 2),
            .y_percent = get_u16(packet + 4)
        };
        if (bridge_native_scale_set(s_edit_profile, &scale) != ESP_OK)
            return BLE_ATT_ERR_UNLIKELY;
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
static int transition_diag_access(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR)
        return BLE_ATT_ERR_UNLIKELY;
    usb_pad_stats_t stats;
    usb_pad_get_stats(&stats);
    uint8_t data[12] = {1, stats.passthrough ? 1 : 0};
    const uint32_t dropped[2] = {
        stats.source_transition_overflows, stats.transition_overflows
    };
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 4; ++i)
            data[2 + k * 4 + i] = (uint8_t)(dropped[k] >> (8 * i));
    data[10] = stats.pending_transitions;
    return append_flat(ctxt->om, data, sizeof(data));
}
#endif


#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
/* Trace is opt-in and contains potentially sensitive physical key states.
 * Both read and write require BLE encryption. The desktop requests records
 * by a stable sequence number; concurrent cursor writes are serialized by
 * the desktop command's connection mutex. */
static uint32_t s_trace_cursor;
static uint16_t s_trace_owner = BLE_HS_CONN_HANDLE_NONE;
static int64_t s_trace_read_deadline_us;
static bool trace_authorized(uint16_t handle)
{
    return handle == s_trace_owner &&
           s_trace_owner != BLE_HS_CONN_HANDLE_NONE &&
           esp_timer_get_time() <= s_trace_read_deadline_us;
}
static void trace_reset_session(void)
{
    input_trace_set_enabled(false);
    input_trace_clear();
    s_trace_owner = BLE_HS_CONN_HANDLE_NONE;
    s_trace_cursor = 0;
    s_trace_read_deadline_us = 0;
}
static int trace_control_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t status[16];
        input_trace_get_status(status);
        return append_flat(ctxt->om, status, sizeof(status));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t cmd[5];
        const int rc = copy_write(ctxt, cmd, sizeof(cmd));
        if (rc) return rc;
        const uint32_t value = (uint32_t)cmd[1] | ((uint32_t)cmd[2] << 8) |
                               ((uint32_t)cmd[3] << 16) | ((uint32_t)cmd[4] << 24);
        if (cmd[0] == 4) {
            if (!trace_authorized(conn_handle)) return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
            s_trace_cursor = value;
            return 0;
        }
        if (value != 0) return BLE_ATT_ERR_UNLIKELY;
        switch (cmd[0]) {
        case 1:
            if (gpio_get_level(CONFIG_APP_TRACE_CONFIRM_GPIO) != 0)
                return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
            s_trace_owner = conn_handle;
            s_trace_read_deadline_us = esp_timer_get_time() + 120000000LL;
            input_trace_clear();
            input_trace_set_enabled(true);
            return 0;
        case 2:
            if (!trace_authorized(conn_handle)) return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
            input_trace_set_enabled(false);
            return 0;
        case 3:
            if (!trace_authorized(conn_handle) &&
                gpio_get_level(CONFIG_APP_TRACE_CONFIRM_GPIO) != 0)
                return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
            trace_reset_session();
            return 0;
        default: return BLE_ATT_ERR_UNLIKELY;
        }
    }
    return BLE_ATT_ERR_UNLIKELY;
}
static int trace_record_access(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (!trace_authorized(conn_handle)) return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    uint8_t data[INPUT_TRACE_PACKET_LEN];
    if (!input_trace_get_event(s_trace_cursor, data))
        return BLE_ATT_ERR_INVALID_OFFSET;
    return append_flat(ctxt->om, data, sizeof(data));
}
/* On-device timeline contains only previously captured physical HID states.
 * No arbitrary packet upload or remote input command is exposed. */
static uint16_t s_timeline_owner = BLE_HS_CONN_HANDLE_NONE;
static int64_t s_timeline_deadline_us;
static bool timeline_authorized(uint16_t conn)
{
    return conn == s_timeline_owner &&
           conn != BLE_HS_CONN_HANDLE_NONE &&
           esp_timer_get_time() < s_timeline_deadline_us;
}
static void timeline_reset_session(void)
{
    diagnostic_timeline_abort_session();
    s_timeline_owner = BLE_HS_CONN_HANDLE_NONE;
    s_timeline_deadline_us = 0;
}
static int timeline_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t status[12];
        diagnostic_timeline_status(status);
        return append_flat(ctxt->om, status, sizeof(status));
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_UNLIKELY;
    uint8_t packet[2];
    const int rc = copy_write(ctxt, packet, sizeof(packet));
    if (rc) return rc;
    if (packet[0] != 1 || packet[1] < 1 || packet[1] > 5)
        return BLE_ATT_ERR_UNLIKELY;
    if (packet[1] == 1) {
        /* Start recording: GPIO confirmation plus an authenticated session. */
        if (gpio_get_level(CONFIG_APP_TRACE_CONFIRM_GPIO) != 0)
            return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
        s_timeline_owner = conn_handle;
        s_timeline_deadline_us = esp_timer_get_time() + 120000000LL;
    } else if (packet[1] == 3) {
        /* Playback is not authorized by an old recording-only confirmation. */
        if (!timeline_authorized(conn_handle) ||
            gpio_get_level(CONFIG_APP_TRACE_CONFIRM_GPIO) != 0)
            return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    } else if (!timeline_authorized(conn_handle)) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    return diagnostic_timeline_command(packet[1]) ? 0 : BLE_ATT_ERR_UNLIKELY;
}
#endif


#if CONFIG_APP_USB_PROXY
/* Not an arbitrary VID/PID setter: the pad can only expose metadata
 * obtained from its own physically attached HID host peripherals. */
static int physical_identity_access(uint16_t conn_handle, uint16_t attr_handle,
                                    struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t status[12];
        usb_pad_proxy_identity_status(status);
        return append_flat(ctxt->om, status, sizeof(status));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t packet[2];
        const int rc = copy_write(ctxt, packet, sizeof(packet));
        if (rc) return rc;
        if (packet[0] != 1 || packet[1] > 1) return BLE_ATT_ERR_UNLIKELY;
        if (packet[1]) {
            uint8_t status[12];
            usb_pad_proxy_identity_status(status);
            if (!(status[1] & 2u)) return BLE_ATT_ERR_UNLIKELY;
        }
        usb_pad_proxy_identity_request(packet[1] != 0);
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
static int native_proxy_access(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t status[12];
        usb_pad_proxy_status(status);
        return append_flat(ctxt->om, status, sizeof(status));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t packet[2];
        int rc = copy_write(ctxt, packet, sizeof(packet));
        if (rc) return rc;
        if (packet[0] != 1 || packet[1] > 1)
            return BLE_ATT_ERR_UNLIKELY;
        bridge_profile_set_native_proxy_enabled(packet[1] != 0);
        usb_pad_proxy_request(packet[1] != 0);
        s_dirty = true;
        return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
#endif


#if CONFIG_APP_OTA_DELIVERY
static uint8_t s_ota_target; /* 0=pad, 1=physical input host via reverse UART */
static int ota_control_access(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t status[OTA_BLE_STATUS_SIZE];
#if CONFIG_APP_OTA_RELAY
        if (s_ota_target && !chip_link_remote_ota_status(status))
            return BLE_ATT_ERR_UNLIKELY;
        else if (!s_ota_target)
#endif
        ota_ble_status(status);
        return append_flat(ctxt->om, status, sizeof(status));
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t packet[OTA_BLE_CONTROL_SIZE];
        const int rc = copy_write(ctxt, packet, sizeof(packet));
        if (rc != 0) return rc;
        if (packet[0] != 1) return BLE_ATT_ERR_UNLIKELY;
        /* The target can only change at BEGIN or a status query, never in
         * the middle of a transferred image without explicit intent. */
        if (packet[1] == 1 || packet[1] == 7) {
            if (packet[18] > 1) return BLE_ATT_ERR_UNLIKELY;
#if CONFIG_APP_OTA_RELAY
            s_ota_target = packet[18];
#else
            if (packet[18] != 0) return BLE_ATT_ERR_UNLIKELY;
#endif
        }
#if CONFIG_APP_OTA_RELAY
        if (s_ota_target)
            return chip_link_remote_ota_control(packet) ? 0 : BLE_ATT_ERR_UNLIKELY;
#endif
        return ota_ble_control(packet) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    return BLE_ATT_ERR_UNLIKELY;
}
static int ota_data_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    const uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len < 5 || len > OTA_BLE_CHUNK_MAX + 4)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t packet[OTA_BLE_CHUNK_MAX + 4];
    if (os_mbuf_copydata(ctxt->om, 0, len, packet) != 0)
        return BLE_ATT_ERR_UNLIKELY;
#if CONFIG_APP_OTA_RELAY
    if (s_ota_target)
        return chip_link_remote_ota_data(packet, (uint8_t)len) ? 0 : BLE_ATT_ERR_UNLIKELY;
#endif
    return ota_ble_data(packet, len) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
}
#endif

static const struct ble_gatt_svc_def s_config_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_info_uuid.u,
                .access_cb = info_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
#if CONFIG_APP_OTA_DELIVERY
            {
                .uuid = &s_ota_control_uuid.u,
                .access_cb = ota_control_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                         BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_ota_data_uuid.u,
                .access_cb = ota_data_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
#endif
            {
                .uuid = &s_settings_uuid.u,
                .access_cb = settings_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_bindings_uuid.u,
                .access_cb = bindings_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_control_uuid.u,
                .access_cb = control_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_motion_uuid.u,
                .access_cb = motion_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_variation_uuid.u,
                .access_cb = variation_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_radial_uuid.u,
                .access_cb = radial_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_telemetry_uuid.u,
                .access_cb = telemetry_access,
                .val_handle = &s_telemetry_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            },
            {
                .uuid = &s_diagnostics_uuid.u,
                .access_cb = diagnostics_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = &s_host_diag_uuid.u,
                .access_cb = host_diag_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = &s_usb_completions_uuid.u,
                .access_cb = usb_completions_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
#if CONFIG_APP_USB_PROXY
            {
                .uuid = &s_native_proxy_uuid.u,
                .access_cb = native_proxy_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_physical_identity_uuid.u,
                .access_cb = physical_identity_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                         BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
#endif
#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
            {
                .uuid = &s_native_axes_uuid.u,
                .access_cb = native_axes_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_transition_diag_uuid.u,
                .access_cb = transition_diag_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = &s_trace_control_uuid.u,
                .access_cb = trace_control_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                         BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_trace_record_uuid.u,
                .access_cb = trace_record_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC,
            },
            {
                .uuid = &s_timeline_uuid.u,
                .access_cb = timeline_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                         BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
#endif
#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH && CONFIG_APP_NATIVE_MOVEMENT_ACTIONS
            {
                .uuid = &s_action_keys_uuid.u,
                .access_cb = actions_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_action_keys_v2_uuid.u,
                .access_cb = actions_v2_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_action_loader_uuid.u,
                .access_cb = action_loader_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_action_extra_timing_uuid.u,
                .access_cb = action_extra_timing_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_action_timing_uuid.u,
                .access_cb = action_timing_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
#endif
            {0},
        },
    },
    {0},
};

static int gap_event(struct ble_gap_event *event, void *arg);

static esp_err_t start_advertising(void)
{
    if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        return ESP_OK;
    }

    struct ble_hs_adv_fields adv = {0};
    adv.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    adv.uuids128 = &s_service_uuid;
    adv.num_uuids128 = 1;
    adv.uuids128_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&adv);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields: rc=%d", rc);
        return ESP_FAIL;
    }

    const char *name = ble_svc_gap_device_name();
    struct ble_hs_adv_fields rsp = {0};
    rsp.name = (uint8_t *)name;
    rsp.name_len = strlen(name);
    rsp.name_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_rsp_set_fields: rc=%d", rc);
        return ESP_FAIL;
    }

    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    rc = ble_gap_adv_start(ble_stack_own_addr_type(), NULL, BLE_HS_FOREVER,
                           &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "ble_gap_adv_start: rc=%d", rc);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "advertising settings service as '%s'", name);
    return ESP_OK;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            ESP_LOGW(TAG, "config connection failed: status=%d", event->connect.status);
            start_advertising();
            return 0;
        }
        s_conn_handle = event->connect.conn_handle;
#if CONFIG_APP_OTA_DELIVERY
        s_ota_target = 0;
#endif
#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
        trace_reset_session();
        timeline_reset_session();
#endif
        s_edit_profile = bridge_profile_active_index();
        s_telemetry_subscribed = false;
        ESP_LOGI(TAG, "configuration app connected, handle=%u", s_conn_handle);
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "configuration app disconnected, reason=%d", event->disconnect.reason);
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
#if CONFIG_APP_OTA_DELIVERY
        s_ota_target = 0;
#endif
#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
        trace_reset_session();
        timeline_reset_session();
#endif
        s_telemetry_subscribed = false;
        start_advertising();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_telemetry_handle) {
            s_telemetry_subscribed = event->subscribe.cur_notify;
            ESP_LOGI(TAG, "telemetry notifications %s",
                     s_telemetry_subscribed ? "enabled" : "disabled");
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "configuration MTU=%u", event->mtu.value);
        return 0;

    default:
        return 0;
    }
}

static void config_task(void *arg)
{
    (void)arg;
    if (!ble_stack_wait_synced(portMAX_DELAY)) {
        vTaskDelete(NULL);
        return;
    }

    if (start_advertising() != ESP_OK) {
        ESP_LOGE(TAG, "cannot start configuration advertising");
    }

    uint32_t hz = CONFIG_APP_BLE_CONFIG_TELEMETRY_HZ;
    if (hz < 1) {
        hz = 1;
    }
    TickType_t period = pdMS_TO_TICKS(1000 / hz);
    if (period < 1) {
        period = 1;
    }

    while (true) {
        vTaskDelay(period);
        if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE ||
            !s_telemetry_subscribed ||
            s_telemetry_handle == 0) {
            continue;
        }

        uint8_t data[TELEMETRY_LEN];
        encode_telemetry(data);
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data, sizeof(data));
        if (!om) {
            continue;
        }

        int rc = ble_gatts_notify_custom(s_conn_handle, s_telemetry_handle, om);
        if (rc != 0 && rc != BLE_HS_ENOTCONN) {
            ESP_LOGD(TAG, "telemetry notify rc=%d", rc);
        }
    }
}

esp_err_t ble_config_start(void)
{
#if CONFIG_APP_USB_PAD && CONFIG_APP_USB_PASSTHROUGH
    const gpio_config_t trace_button = {
        .pin_bit_mask = 1ULL << CONFIG_APP_TRACE_CONFIRM_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t trace_gpio_err = gpio_config(&trace_button);
    if (trace_gpio_err != ESP_OK) return trace_gpio_err;
#endif
    int rc = ble_svc_gap_device_name_set(CONFIG_APP_BLE_CONFIG_DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_svc_gap_device_name_set: rc=%d", rc);
        return ESP_FAIL;
    }

    rc = ble_gatts_count_cfg(s_config_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg: rc=%d", rc);
        return ESP_FAIL;
    }
    rc = ble_gatts_add_svcs(s_config_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs: rc=%d", rc);
        return ESP_FAIL;
    }

    s_edit_profile = bridge_profile_active_index();
    if (xTaskCreate(config_task, "ble_config", 4096, NULL, 4, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "BLE configuration service registered (protocol %d, telemetry %d Hz)",
             BLE_CONFIG_PROTOCOL_VERSION, CONFIG_APP_BLE_CONFIG_TELEMETRY_HZ);
    return ESP_OK;
}

void ble_config_set_telemetry(const ble_config_telemetry_t *telemetry)
{
    if (!telemetry) {
        return;
    }
    taskENTER_CRITICAL(&s_telemetry_mux);
    s_telemetry = *telemetry;
    taskEXIT_CRITICAL(&s_telemetry_mux);
}

bool ble_config_is_connected(void)
{
    return s_conn_handle != BLE_HS_CONN_HANDLE_NONE;
}
