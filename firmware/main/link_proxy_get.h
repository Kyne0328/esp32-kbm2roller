#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Bounded, correlated synchronous HID Get_Report reply reassembly.
 * UART frame integrity is verified by chip_link before this is called.
 * Reply: token, status (0 success), total, offset, length, payload. */
typedef struct {
    uint8_t token, total, position, status;
    uint8_t data[64];
    bool pending;
} link_proxy_get_rx_t;
typedef enum {
    LINK_PROXY_GET_IGNORED = 0,
    LINK_PROXY_GET_MORE = 1,
    LINK_PROXY_GET_READY = 2,
    LINK_PROXY_GET_FAILED = 3
} link_proxy_get_result_t;
void link_proxy_get_begin(link_proxy_get_rx_t *rx, uint8_t token);
link_proxy_get_result_t link_proxy_get_feed(link_proxy_get_rx_t *rx,
                                           const uint8_t *packet, uint8_t len);
