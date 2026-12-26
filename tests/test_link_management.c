#include <assert.h>
#include <stdio.h>
#include "../firmware/main/link_management.h"
int main(void)
{
    uint8_t req[LINK_MGMT_REQ_LEN], reply[LINK_MGMT_REPLY_LEN];
    link_mgmt_request_t decoded;
    link_mgmt_reply_t response;
    link_mgmt_encode_request(42, req);
    assert(link_mgmt_decode_request(req, sizeof(req), &decoded));
    assert(decoded.id == 42 && decoded.operation == LINK_MGMT_OP_CAPABILITIES);
    assert(!link_mgmt_decode_request(req, 3, &decoded));
    req[0] = 2;
    assert(!link_mgmt_decode_request(req, sizeof(req), &decoded));
    req[0] = LINK_MGMT_VERSION;
    req[3] = 0xff;
    assert(!link_mgmt_decode_request(req, sizeof(req), &decoded));
    req[3] = 0;
    assert(link_mgmt_decode_request(req, sizeof(req), &decoded));
    link_mgmt_encode_reply(&decoded, LINK_MGMT_CAP_XINPUT | LINK_MGMT_CAP_NATIVE_HID, reply);
    assert(link_mgmt_decode_reply(reply, sizeof(reply), &response));
    assert(response.id == 42 && response.capabilities == 3);
    reply[1] = 0xff;
    assert(!link_mgmt_decode_reply(reply, sizeof(reply), &response));
    puts("inter-chip management envelope tests passed");
    return 0;
}
