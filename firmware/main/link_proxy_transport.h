#pragma once
/* Bounded, reliable object transfer layered on existing CRC8 UART framing.
 * Transfer frames are transport-level only: no arbitrary remote commands,
 * no USB pointer addresses, and no raw memory offsets beyond this buffer.
 * Caller sends at most one frame per iteration to keep HID input prioritized. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define LINK_PROXY_VERSION 1u
#define LINK_PROXY_CAPACITY 1024u
#define LINK_PROXY_FRAME_LIMIT 64u
#define LINK_PROXY_CHUNK 60u
#define LINK_PROXY_TYPE_BEGIN 0x40u
#define LINK_PROXY_TYPE_DATA 0x41u
#define LINK_PROXY_TYPE_END 0x42u
#define LINK_PROXY_TYPE_ACK 0x43u
#define LINK_PROXY_KIND_DESCRIPTOR 1u
#define LINK_PROXY_KIND_DETACH 2u
#define LINK_PROXY_KIND_IDENTITY 3u
#define LINK_PROXY_ACK_OK 0u
#define LINK_PROXY_ACK_INVALID 1u
#define LINK_PROXY_ACK_CRC 2u
typedef struct {
    uint8_t data[LINK_PROXY_CAPACITY];
    uint16_t length;
    uint16_t position;
    uint8_t token;
    uint8_t kind;
    uint8_t slot;
    uint8_t state;
    uint8_t retries;
    uint32_t deadline_ms;
} link_proxy_tx_t;
typedef struct {
    uint8_t data[LINK_PROXY_CAPACITY];
    uint16_t length;
    uint16_t position;
    uint16_t expected_crc;
    uint8_t token;
    uint8_t kind;
    uint8_t slot;
    bool active;
    bool completed;
    uint8_t last_token;
} link_proxy_rx_t;
typedef enum { LINK_PROXY_PENDING, LINK_PROXY_READY, LINK_PROXY_INVALID } link_proxy_result_t;
uint16_t link_proxy_crc16(const uint8_t *bytes, size_t length);
bool link_proxy_tx_start(link_proxy_tx_t *tx, uint8_t token, uint8_t kind,
                         uint8_t slot, const uint8_t *bytes, uint16_t length);
/* Result false means no frame this iteration; data buffer must fit 64 bytes. */
bool link_proxy_tx_poll(link_proxy_tx_t *tx, uint32_t now_ms,
                        uint8_t *type, uint8_t payload[LINK_PROXY_FRAME_LIMIT],
                        uint8_t *length);
bool link_proxy_tx_ack(link_proxy_tx_t *tx, const uint8_t *payload, uint8_t length);
link_proxy_result_t link_proxy_rx_feed(link_proxy_rx_t *rx, uint8_t type,
                                      const uint8_t *payload, uint8_t length,
                                      uint8_t ack[2]);
