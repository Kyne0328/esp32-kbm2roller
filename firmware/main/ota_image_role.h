#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Prevent cross-flashing the pad image onto the input-host OTA slot and vice
 * versa. Every optional OTA firmware build embeds one unique, compile-time
 * role marker, and the receiver checks its streamed app image before boot. */
#define OTA_ROLE_PAD_MARKER "ESP32KK_OTA_PAD_ROLE_V1"
#define OTA_ROLE_INPUT_MARKER "ESP32KK_OTA_INPUT_ROLE_V1"
#define OTA_ROLE_MAX_MARKER 64
typedef struct {
    uint8_t matched;
    bool found;
} ota_role_scanner_t;
void ota_role_scan(ota_role_scanner_t *state, const uint8_t *bytes, size_t length,
                   const char *marker);
