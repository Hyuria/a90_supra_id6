#include <string.h>
#include "most_proto.h"

size_t most_tunnel_build(uint8_t *out, size_t cap, uint8_t src, uint8_t tgt, uint16_t routine,
                         uint8_t ecu, const uint8_t *inner, size_t inner_len)
{
    if (inner_len > 0xFFFFu || inner_len > cap || cap - inner_len < 9) return 0;
    out[0] = src; out[1] = tgt;
    out[2] = 0x31; out[3] = 0x01;
    out[4] = (uint8_t)(routine >> 8); out[5] = (uint8_t)routine;
    out[6] = ecu;
    out[7] = (uint8_t)(inner_len >> 8); out[8] = (uint8_t)inner_len;
    if (inner_len) memcpy(out + 9, inner, inner_len);
    return inner_len + 9;
}

int most_tunnel_parse(const uint8_t *p, size_t n, uint16_t routine, uint8_t *ecu_out,
                      uint8_t *inner_out, size_t cap, size_t *inner_len)
{
    size_t len;
    *inner_len = 0;
    if (ecu_out) *ecu_out = 0;
    if (n < 7 || p[0] != 0x71 || p[1] != 0x01) return -1;
    if (p[2] != (uint8_t)(routine >> 8) || p[3] != (uint8_t)routine) return -1;
    /* p[4] is the ECU position. Reported, not enforced -- see the header. Rejecting on it
       would be the right fix for cross-attribution (the routine id is identical on every
       tunnelled request, the bus scan sends a byte-identical 22 F1 90 to all 256 addresses
       with a 2 s wait floor each, and the gauge loop now addresses 0x12 and 0x18), but we
       have no capture of a non-DME reply from the car, so we cannot yet say whether this
       byte echoes the target. Enforcing it on a guess would blank the TRANS tile. */
    if (ecu_out) *ecu_out = p[4];
    len = ((size_t)p[5] << 8) | p[6];
    if (len > n - 7 || len > cap) return -1;
    if (len) memcpy(inner_out, p + 7, len);
    *inner_len = len;
    return 0;
}
