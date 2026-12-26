#include "sdkconfig.h"
#include "ota_ble.h"
#include "ota_image_role.h"
#if CONFIG_APP_USB_PAD
#define OTA_EXPECTED_ROLE OTA_ROLE_PAD_MARKER
#elif CONFIG_APP_USB_HID_HOST
#define OTA_EXPECTED_ROLE OTA_ROLE_INPUT_MARKER
#else
#error "OTA image writer must be built for a pad or input-host board"
#endif
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"
#include <string.h>

static const char *TAG = "ota_ble";
typedef struct {
    esp_ota_handle_t handle;
    const esp_partition_t *partition;
    mbedtls_sha256_context digest;
    uint32_t expected_size;
    uint32_t received_size;
    int64_t last_activity_us;
    uint8_t target_hash[32];
    uint8_t hash_parts;
    ota_role_scanner_t role_scanner;
    uint8_t state; /* 0=idle, 1=writing, 2=bootable, 3=failed */
    uint8_t error;
    bool active;
} ota_state_t;
static ota_state_t s_ota;

static void put32(uint8_t *out, uint32_t value)
{
    for (int i = 0; i < 4; ++i) out[i] = (uint8_t)(value >> (i * 8));
}
static uint32_t read32(const uint8_t *in)
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}
static void abort_transfer(uint8_t reason)
{
    if (s_ota.active) (void)esp_ota_abort(s_ota.handle);
    mbedtls_sha256_free(&s_ota.digest);
    s_ota.active = false;
    s_ota.error = reason;
    s_ota.state = reason ? 3 : 0;
}
static bool physical_confirmed(void)
{
    return gpio_get_level(CONFIG_APP_OTA_CONFIRM_GPIO) == 0;
}
static void expire_if_idle(void)
{
    if (s_ota.active && esp_timer_get_time() - s_ota.last_activity_us > 30000000)
        abort_transfer(1);
}
esp_err_t ota_ble_init(void)
{
    const gpio_config_t button = {
        .pin_bit_mask = 1ULL << CONFIG_APP_OTA_CONFIRM_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&button);
    if (err != ESP_OK) return err;
    memset(&s_ota, 0, sizeof(s_ota));
    ESP_LOGW(TAG, "OTA update requires physical GPIO%d button held low at BEGIN",
             CONFIG_APP_OTA_CONFIRM_GPIO);
    /* The string is intentionally embedded in the app image, so OTA receivers
     * can identify build roles before selecting a boot partition. */
    ESP_LOGI(TAG, "OTA image role: %s", OTA_EXPECTED_ROLE);
    return ESP_OK;
}
void ota_ble_status(uint8_t out[OTA_BLE_STATUS_SIZE])
{
    expire_if_idle();
    memset(out, 0, OTA_BLE_STATUS_SIZE);
    out[0] = 1;
    out[1] = s_ota.state;
    out[2] = s_ota.error;
    out[3] = s_ota.hash_parts;
    put32(out + 4, s_ota.expected_size);
    put32(out + 8, s_ota.received_size);
    out[12] = physical_confirmed() ? 1 : 0;
    out[13] = s_ota.partition ? (uint8_t)s_ota.partition->subtype : 0;
}
esp_err_t ota_ble_control(const uint8_t packet[OTA_BLE_CONTROL_SIZE])
{
    if (!packet || packet[0] != 1) return ESP_ERR_INVALID_ARG;
    expire_if_idle();
    const uint8_t operation = packet[1];
    if (operation == 1) { /* BEGIN expected_size, requires physical button */
        if (s_ota.active || !physical_confirmed())
            return ESP_ERR_INVALID_STATE;
        const uint32_t size = read32(packet + 2);
        const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
        if (!target || !size || size > target->size ||
            size < 512)
            return ESP_ERR_INVALID_SIZE;
        if (s_ota.state == 2) return ESP_ERR_INVALID_STATE;
        memset(&s_ota, 0, sizeof(s_ota));
        s_ota.partition = target;
        s_ota.expected_size = size;
        esp_err_t err = esp_ota_begin(target, size, &s_ota.handle);
        if (err != ESP_OK) { s_ota.error = 2; s_ota.state = 3; return err; }
        mbedtls_sha256_init(&s_ota.digest);
        if (mbedtls_sha256_starts(&s_ota.digest, 0) != 0) {
            abort_transfer(3);
            return ESP_FAIL;
        }
        s_ota.active = true;
        s_ota.state = 1;
        s_ota.last_activity_us = esp_timer_get_time();
        ESP_LOGI(TAG, "physical-confirmed OTA begin, %lu bytes", (unsigned long)size);
        return ESP_OK;
    }
    if (operation == 7) { /* STATUS, no side effects */
        return ESP_OK;
    }
    if (operation == 5) { /* ABORT */
        if (!s_ota.active) return ESP_ERR_INVALID_STATE;
        abort_transfer(0);
        return ESP_OK;
    }
    if (operation == 6) { /* BOOT selected OTA partition, physical confirmation */
        if (s_ota.active || s_ota.state != 2 || !physical_confirmed())
            return ESP_ERR_INVALID_STATE;
        /* The GATT response must finish before restart: desktop will request
         * reboot with a separate explicit command on the next session. */
        return ESP_OK;
    }
    if (!s_ota.active) return ESP_ERR_INVALID_STATE;
    if (operation == 2 || operation == 3) {
        const uint8_t part = operation == 2 ? 1u : 2u;
        if (s_ota.hash_parts & part) return ESP_ERR_INVALID_STATE;
        memcpy(s_ota.target_hash + (part == 1 ? 0 : 16), packet + 2, 16);
        s_ota.hash_parts |= part;
        s_ota.last_activity_us = esp_timer_get_time();
        return ESP_OK;
    }
    if (operation == 4) { /* FINALIZE */
        if (s_ota.hash_parts != 3 || s_ota.received_size != s_ota.expected_size)
            return ESP_ERR_INVALID_STATE;
        if (!s_ota.role_scanner.found) {
            abort_transfer(9);
            ESP_LOGE(TAG, "refusing OTA image intended for another ESP32 role");
            return ESP_ERR_INVALID_ARG;
        }
        uint8_t computed[32];
        const int hrc = mbedtls_sha256_finish(&s_ota.digest, computed);
        if (hrc != 0 || memcmp(computed, s_ota.target_hash, 32) != 0) {
            abort_transfer(4); /* no boot partition update for corrupt data */
            return ESP_ERR_INVALID_CRC;
        }
        mbedtls_sha256_free(&s_ota.digest);
        const esp_err_t validated = esp_ota_end(s_ota.handle);
        s_ota.active = false; /* end consumes handle even on failure */
        if (validated != ESP_OK) {
            s_ota.state = 3; s_ota.error = 5;
            return validated;
        }
        const esp_err_t selected = esp_ota_set_boot_partition(s_ota.partition);
        if (selected != ESP_OK) {
            s_ota.state = 3; s_ota.error = 6;
            return selected;
        }
        s_ota.state = 2;
        s_ota.error = 0;
        ESP_LOGI(TAG, "OTA validated; new boot partition selected");
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}
esp_err_t ota_ble_data(const uint8_t *data, uint16_t len)
{
    expire_if_idle();
    if (!data || len < 5 || len > OTA_BLE_CHUNK_MAX + 4 ||
        !s_ota.active || s_ota.state != 1) return ESP_ERR_INVALID_STATE;
    const uint32_t offset = read32(data);
    const size_t count = len - 4;
    if (offset != s_ota.received_size ||
        count > s_ota.expected_size - s_ota.received_size)
        return ESP_ERR_INVALID_ARG;
    const esp_err_t written = esp_ota_write(s_ota.handle, data + 4, count);
    if (written != ESP_OK) {
        abort_transfer(7);
        return written;
    }
    if (mbedtls_sha256_update(&s_ota.digest, data + 4, count) != 0) {
        abort_transfer(8);
        return ESP_FAIL;
    }
    ota_role_scan(&s_ota.role_scanner, data + 4, count, OTA_EXPECTED_ROLE);
    s_ota.received_size += (uint32_t)count;
    s_ota.last_activity_us = esp_timer_get_time();
    return ESP_OK;
}
