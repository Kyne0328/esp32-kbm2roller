#pragma once
/* Explicitly opt-in ESP32-S3 pad update over BLE, physically authorized.
 * Only compiled for a dual-slot OTA partition configuration. */
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#define OTA_BLE_CONTROL_SIZE 20
#define OTA_BLE_CHUNK_MAX 16
#define OTA_BLE_STATUS_SIZE 20
esp_err_t ota_ble_init(void);
void ota_ble_status(uint8_t packet[OTA_BLE_STATUS_SIZE]);
esp_err_t ota_ble_control(const uint8_t packet[OTA_BLE_CONTROL_SIZE]);
esp_err_t ota_ble_data(const uint8_t *packet, uint16_t length);
