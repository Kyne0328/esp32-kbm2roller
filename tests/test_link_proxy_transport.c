#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/link_proxy_transport.h"
int main(void)
{
    static link_proxy_tx_t tx = {0};
    static link_proxy_rx_t rx = {0};
    uint8_t src[512] = {0};
    for (unsigned i = 0; i < sizeof(src); ++i) src[i] = (uint8_t)(i * 13u);
    assert(link_proxy_tx_start(&tx, 77, LINK_PROXY_KIND_DESCRIPTOR, 1,
                               src, sizeof(src)));
    uint8_t type, frame[LINK_PROXY_FRAME_LIMIT], len, ack[2] = {0};
    bool ready = false, end = false;
    for (unsigned tick = 0; tick < 100; ++tick) {
        if (!link_proxy_tx_poll(&tx, tick, &type, frame, &len)) break;
        link_proxy_result_t result = link_proxy_rx_feed(&rx, type, frame, len, ack);
        assert(result != LINK_PROXY_INVALID);
        if (result == LINK_PROXY_READY) ready = true;
        if (type == LINK_PROXY_TYPE_END) end = true;
    }
    assert(ready && end && rx.completed && rx.length == sizeof(src));
    assert(memcmp(rx.data, src, sizeof(src)) == 0);
    assert(ack[0] == 77 && ack[1] == LINK_PROXY_ACK_OK);
    assert(link_proxy_tx_ack(&tx, ack, 2) && tx.state == 0);
    assert(!link_proxy_tx_ack(&tx, ack, 2));
    assert(!link_proxy_tx_start(&tx, 9, 99, 0, src, 1));
    assert(!link_proxy_tx_start(&tx, 9, 1, 0, src, 0));
    assert(!link_proxy_tx_start(&tx, 9, 1, 0, src, 1025));

    memset(&tx, 0, sizeof(tx));
    memset(&rx, 0, sizeof(rx));
    assert(link_proxy_tx_start(&tx, 10, LINK_PROXY_KIND_DESCRIPTOR, 0, src, 12));
    assert(link_proxy_tx_poll(&tx, 0, &type, frame, &len));
    assert(type == LINK_PROXY_TYPE_BEGIN);
    assert(link_proxy_rx_feed(&rx, type, frame, len, ack) == LINK_PROXY_PENDING);
    assert(link_proxy_tx_poll(&tx, 1, &type, frame, &len));
    frame[4] ^= 0x04;
    assert(link_proxy_rx_feed(&rx, type, frame, len, ack) == LINK_PROXY_PENDING);
    assert(link_proxy_tx_poll(&tx, 2, &type, frame, &len));
    assert(link_proxy_rx_feed(&rx, type, frame, len, ack) == LINK_PROXY_INVALID);
    assert(ack[1] == LINK_PROXY_ACK_CRC);
    assert(!link_proxy_tx_ack(&tx, ack, 2) && tx.state == 1);

    memset(&tx, 0, sizeof(tx));
    memset(&rx, 0, sizeof(rx));
    assert(link_proxy_tx_start(&tx, 13, LINK_PROXY_KIND_IDENTITY, 0, src, 32));
    bool id_ready = false;
    for (unsigned tick = 0; tick < 20; ++tick) {
        if (!link_proxy_tx_poll(&tx, tick, &type, frame, &len)) break;
        const link_proxy_result_t result = link_proxy_rx_feed(&rx, type, frame, len, ack);
        assert(result != LINK_PROXY_INVALID);
        if (result == LINK_PROXY_READY) id_ready = true;
    }
    assert(id_ready && rx.kind == LINK_PROXY_KIND_IDENTITY && rx.slot == 0);
    assert(rx.length == 32 && !memcmp(rx.data, src, 32));
    assert(link_proxy_tx_ack(&tx, ack, 2));
    /* Out-of-order and oversized fragments cannot modify reassembly state. */
    uint8_t begin[8] = {1,12,1,0,16,0,0,0};
    uint8_t bad[5] = {12,1,0,1,0};
    assert(link_proxy_rx_feed(&rx, LINK_PROXY_TYPE_BEGIN, begin, 8, ack) ==
           LINK_PROXY_PENDING);
    assert(link_proxy_rx_feed(&rx, LINK_PROXY_TYPE_DATA, bad, 5, ack) ==
           LINK_PROXY_INVALID);
    assert(rx.position == 0);
    puts("reliable proxy link transfer tests passed");
    return 0;
}
