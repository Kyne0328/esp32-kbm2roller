/*
 * USB host role: reads a keyboard and a mouse over USB, through a hub.
 *
 * Hub support is a real Kconfig option in IDF 5.5.1 (CONFIG_USB_HOST_HUBS_SUPPORTED, plus
 * USB_HOST_HUB_MULTI_LEVEL for chained hubs) and not an experimental flag - ESP-IDF's own
 * usb/host/hid example turns it on in its defaults. Without it the host serves exactly one
 * directly attached device, which is not enough for keyboard AND mouse.
 *
 * Report decoding stays in the boot protocol. Both classes of device are asked for it
 * explicitly (SET_PROTOCOL 0), because that gives a fixed 8-byte keyboard and 3+ byte mouse
 * layout with no report-map parsing - and because the BLE side already taught us how much
 * grief per-device report maps cause (AGENTS.md 4.10, 4.16).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Installs the USB host stack and the HID class driver, and starts the event task. */
esp_err_t usb_hid_host_start(void);

/* Number of HID interfaces currently open (keyboard and mouse count separately). */
int usb_hid_host_device_count(void);

/* Read-only physical USB host activity. Unhandled includes vendor-only reports. */
typedef struct {
    uint32_t reports;
    uint32_t unhandled;
    uint32_t transfer_errors;
    uint8_t interfaces;
} usb_hid_host_stats_t;
void usb_hid_host_get_stats(usb_hid_host_stats_t *out);

#ifdef __cplusplus
}
#endif

/* Queue one standard LED output report for attached boot-protocol keyboards.
 * Does not guess vendor/report-protocol LED layouts. */
void usb_hid_host_request_keyboard_leds(uint8_t leds);

#if CONFIG_APP_USB_PROXY && CONFIG_APP_LINK_SENDER
/* Queued physical report-protocol Set_Report; only for a descriptor-selected
 * interface, valid Output/Feature type and bounded 64-byte reports. */
bool usb_hid_host_request_proxy_set_report(uint8_t address, uint8_t iface,
                                           uint8_t report_type, uint8_t report_id,
                                           const uint8_t *data, uint8_t len);
/* On-demand physical HID Feature/Output GET_REPORT (no guessed cache). */
bool usb_hid_host_request_proxy_get_report(uint8_t token, uint8_t address,
                                           uint8_t iface, uint8_t report_type,
                                           uint8_t report_id, uint8_t max_length);
#endif
