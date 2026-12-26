#include "link_proxy_get.h"
#include <string.h>

void link_proxy_get_begin(link_proxy_get_rx_t *rx, uint8_t token)
{
    if (!rx) return;
    memset(rx, 0, sizeof(*rx));
    rx->token = token;
    rx->pending = true;
}
link_proxy_get_result_t link_proxy_get_feed(link_proxy_get_rx_t *rx,
                                           const uint8_t *packet, uint8_t len)
{
    if (!rx || !packet || !rx->pending || len < 5 ||
        packet[0] != rx->token || packet[4] != len - 5 ||
        packet[2] > sizeof(rx->data) ||
        (unsigned)packet[3] + packet[4] > packet[2] ||
        packet[3] != rx->position) return LINK_PROXY_GET_IGNORED;
    if (packet[1] != 0) {
        if (packet[2] || packet[3] || packet[4]) return LINK_PROXY_GET_IGNORED;
        rx->status = packet[1];
        rx->pending = false;
        return LINK_PROXY_GET_FAILED;
    }
    if (!packet[2] || !packet[4]) return LINK_PROXY_GET_IGNORED;
    if (!rx->position) rx->total = packet[2];
    else if (packet[2] != rx->total) return LINK_PROXY_GET_IGNORED;
    memcpy(rx->data + rx->position, packet + 5, packet[4]);
    rx->position += packet[4];
    if (rx->position == rx->total) {
        rx->status = 0;
        rx->pending = false;
        return LINK_PROXY_GET_READY;
    }
    return LINK_PROXY_GET_MORE;
}
