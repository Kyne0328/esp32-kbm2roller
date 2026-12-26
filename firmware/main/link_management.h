#pragma once
/* Bounded, versioned UART management envelopes. No external HID injection. */
#include <stdbool.h>
#include <stdint.h>
#define LINK_MGMT_VERSION 1u
#define LINK_MGMT_REQ_LEN 4u
#define LINK_MGMT_REPLY_LEN 5u
#define LINK_MGMT_OP_CAPABILITIES 1u
#define LINK_MGMT_CAP_XINPUT 0x01u
#define LINK_MGMT_CAP_NATIVE_HID 0x02u
#define LINK_MGMT_CAP_BLE_CONFIG 0x04u
#define LINK_MGMT_CAP_ACTIONS 0x08u
typedef struct {
    uint8_t operation;
    uint8_t id;
} link_mgmt_request_t;
typedef struct {
    uint8_t operation;
    uint8_t id;
    uint8_t status;
    uint8_t capabilities;
} link_mgmt_reply_t;
void link_mgmt_encode_request(uint8_t id, uint8_t packet[LINK_MGMT_REQ_LEN]);
bool link_mgmt_decode_request(const uint8_t *packet, uint8_t len,
                              link_mgmt_request_t *out);
void link_mgmt_encode_reply(const link_mgmt_request_t *request,
                            uint8_t capabilities,
                            uint8_t packet[LINK_MGMT_REPLY_LEN]);
bool link_mgmt_decode_reply(const uint8_t *packet, uint8_t len,
                            link_mgmt_reply_t *out);
