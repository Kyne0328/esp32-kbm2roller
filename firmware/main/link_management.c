#include "link_management.h"
void link_mgmt_encode_request(uint8_t id, uint8_t packet[LINK_MGMT_REQ_LEN])
{
    if (!packet) return;
    packet[0] = LINK_MGMT_VERSION;
    packet[1] = LINK_MGMT_OP_CAPABILITIES;
    packet[2] = id;
    packet[3] = 0; /* reserved: rejects unknown operation parameters */
}
bool link_mgmt_decode_request(const uint8_t *p, uint8_t len,
                              link_mgmt_request_t *out)
{
    if (!p || !out || len != LINK_MGMT_REQ_LEN ||
        p[0] != LINK_MGMT_VERSION || p[1] != LINK_MGMT_OP_CAPABILITIES ||
        p[3] != 0) return false;
    out->operation = p[1];
    out->id = p[2];
    return true;
}
void link_mgmt_encode_reply(const link_mgmt_request_t *req,
                            uint8_t caps, uint8_t packet[LINK_MGMT_REPLY_LEN])
{
    if (!req || !packet) return;
    packet[0] = LINK_MGMT_VERSION;
    packet[1] = req->operation;
    packet[2] = req->id;
    packet[3] = 0; /* status OK */
    packet[4] = caps;
}
bool link_mgmt_decode_reply(const uint8_t *p, uint8_t len, link_mgmt_reply_t *out)
{
    if (!p || !out || len != LINK_MGMT_REPLY_LEN ||
        p[0] != LINK_MGMT_VERSION || p[1] != LINK_MGMT_OP_CAPABILITIES ||
        p[3] != 0) return false;
    out->operation = p[1];
    out->id = p[2];
    out->status = p[3];
    out->capabilities = p[4];
    return true;
}
