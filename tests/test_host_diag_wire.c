#include <assert.h>
#include <stdio.h>
#include "../firmware/main/host_diag_wire.h"

int main(void)
{
    uint8_t wire[8] = {0};
    host_diag_encode(wire, 3, 1234, 27, 8);
    host_diag_wire_t d = host_diag_decode(wire);
    assert(d.interfaces == 3 && d.reports == 1234);
    assert(d.unhandled == 27 && d.transfer_errors == 8);
    host_diag_encode(wire, 5, UINT32_MAX, 90000, 65000);
    d = host_diag_decode(wire);
    assert(d.reports == UINT16_MAX && d.unhandled == UINT16_MAX);
    assert(d.transfer_errors == 65000);
    puts("physical HID host diagnostics wire tests passed");
    return 0;
}
