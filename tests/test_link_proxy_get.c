#include <assert.h>
#include <string.h>
#include "link_proxy_get.h"
int main(void)
{
    link_proxy_get_rx_t rx = {0};
    link_proxy_get_begin(&rx, 7);
    const uint8_t a[] = {7,0,5,0,3,0x11,0x22,0x33};
    const uint8_t b[] = {7,0,5,3,2,0x44,0x55};
    assert(link_proxy_get_feed(&rx,a,sizeof(a)) == LINK_PROXY_GET_MORE);
    const uint8_t skip[] = {6,0,5,3,2,0xaa,0xbb};
    assert(link_proxy_get_feed(&rx,skip,sizeof(skip)) == LINK_PROXY_GET_IGNORED);
    assert(link_proxy_get_feed(&rx,b,sizeof(b)) == LINK_PROXY_GET_READY);
    assert(rx.position == 5 && !rx.pending && rx.status == 0);
    assert(memcmp(rx.data,(uint8_t[]){0x11,0x22,0x33,0x44,0x55},5) == 0);
    link_proxy_get_begin(&rx, 8);
    const uint8_t error[] = {8,1,0,0,0};
    assert(link_proxy_get_feed(&rx,error,sizeof(error)) == LINK_PROXY_GET_FAILED);
    assert(!rx.pending && rx.status == 1);
    link_proxy_get_begin(&rx, 9);
    uint8_t oversize[] = {9,0,65,0,1,1};
    assert(link_proxy_get_feed(&rx,oversize,sizeof(oversize)) == LINK_PROXY_GET_IGNORED);
    assert(rx.pending);
    uint8_t wrongoff[] = {9,0,5,2,1,1};
    assert(link_proxy_get_feed(&rx,wrongoff,sizeof(wrongoff)) == LINK_PROXY_GET_IGNORED);
    return 0;
}
