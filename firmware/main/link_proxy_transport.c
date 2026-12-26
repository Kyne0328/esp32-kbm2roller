#include "link_proxy_transport.h"
#include <string.h>
uint16_t link_proxy_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xffff;
    if (!data && length) return 0;
    for (size_t i = 0; i < length; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
    }
    return crc;
}
bool link_proxy_tx_start(link_proxy_tx_t *tx, uint8_t token, uint8_t kind,
                         uint8_t slot, const uint8_t *data, uint16_t length)
{
    if (!tx || !data || !length || length > LINK_PROXY_CAPACITY ||
        tx->state || (kind != LINK_PROXY_KIND_DESCRIPTOR &&
                      kind != LINK_PROXY_KIND_DETACH &&
                      kind != LINK_PROXY_KIND_IDENTITY)) return false;
    memcpy(tx->data, data, length);
    tx->length = length;
    tx->position = 0;
    tx->token = token;
    tx->kind = kind;
    tx->slot = slot;
    tx->state = 1;
    tx->retries = 0;
    tx->deadline_ms = 0;
    return true;
}
bool link_proxy_tx_poll(link_proxy_tx_t *tx, uint32_t now_ms,
                        uint8_t *type, uint8_t bytes[LINK_PROXY_FRAME_LIMIT],
                        uint8_t *length)
{
    if (!tx || !type || !bytes || !length || tx->state == 0) return false;
    if (tx->state == 4) {
        if ((int32_t)(now_ms - tx->deadline_ms) < 0) return false;
        if (tx->retries >= 3) { tx->state = 0; return false; }
        ++tx->retries;
        tx->position = 0;
        tx->state = 1;
    }
    if (tx->state == 1) {
        const uint16_t crc = link_proxy_crc16(tx->data, tx->length);
        bytes[0] = LINK_PROXY_VERSION;
        bytes[1] = tx->token;
        bytes[2] = tx->kind;
        bytes[3] = tx->slot;
        bytes[4] = (uint8_t)tx->length;
        bytes[5] = (uint8_t)(tx->length >> 8);
        bytes[6] = (uint8_t)crc;
        bytes[7] = (uint8_t)(crc >> 8);
        *type = LINK_PROXY_TYPE_BEGIN;
        *length = 8;
        tx->state = 2;
        return true;
    }
    if (tx->state == 2) {
        const uint16_t remaining = tx->length - tx->position;
        if (!remaining) {
            tx->state = 3;
        } else {
            const uint8_t n = remaining > LINK_PROXY_CHUNK ? LINK_PROXY_CHUNK
                                                            : (uint8_t)remaining;
            bytes[0] = tx->token;
            bytes[1] = (uint8_t)tx->position;
            bytes[2] = (uint8_t)(tx->position >> 8);
            bytes[3] = n;
            memcpy(bytes + 4, tx->data + tx->position, n);
            *type = LINK_PROXY_TYPE_DATA;
            *length = n + 4;
            tx->position += n;
            return true;
        }
    }
    if (tx->state == 3) {
        bytes[0] = tx->token;
        *type = LINK_PROXY_TYPE_END;
        *length = 1;
        tx->state = 4;
        tx->deadline_ms = now_ms + 500;
        return true;
    }
    return false;
}
bool link_proxy_tx_ack(link_proxy_tx_t *tx, const uint8_t *p, uint8_t length)
{
    if (!tx || !p || length != 2 || tx->state != 4 ||
        p[0] != tx->token) return false;
    if (p[1] == LINK_PROXY_ACK_OK) {
        tx->state = 0;
        return true;
    }
    if (tx->retries < 3) {
        ++tx->retries;
        tx->state = 1;
        tx->position = 0;
    } else tx->state = 0;
    return false;
}
link_proxy_result_t link_proxy_rx_feed(link_proxy_rx_t *rx, uint8_t type,
                                      const uint8_t *p, uint8_t len, uint8_t ack[2])
{
    if (!rx || !p || !ack) return LINK_PROXY_INVALID;
    if (type == LINK_PROXY_TYPE_BEGIN) {
        if (len != 8 || p[0] != LINK_PROXY_VERSION ||
            (p[2] != LINK_PROXY_KIND_DESCRIPTOR &&
              p[2] != LINK_PROXY_KIND_DETACH &&
              p[2] != LINK_PROXY_KIND_IDENTITY))
            return LINK_PROXY_INVALID;
        const uint16_t length = (uint16_t)p[4] | ((uint16_t)p[5] << 8);
        if (!length || length > LINK_PROXY_CAPACITY) return LINK_PROXY_INVALID;
        /* A BEGIN retransmission must restart cleanly, never append duplicate
         * chunks or accept a stale completion from a previous generation. */
        rx->active = true;
        rx->completed = false;
        rx->length = length;
        rx->position = 0;
        rx->token = p[1];
        rx->kind = p[2];
        rx->slot = p[3];
        rx->expected_crc = (uint16_t)p[6] | ((uint16_t)p[7] << 8);
        return LINK_PROXY_PENDING;
    }
    if (type == LINK_PROXY_TYPE_DATA) {
        if (!rx->active || len < 5 || p[0] != rx->token ||
            p[3] != len - 4 || p[3] > LINK_PROXY_CHUNK)
            return LINK_PROXY_INVALID;
        const uint16_t offset = (uint16_t)p[1] | ((uint16_t)p[2] << 8);
        if (offset != rx->position ||
            (unsigned)rx->position + p[3] > rx->length)
            return LINK_PROXY_INVALID;
        memcpy(rx->data + rx->position, p + 4, p[3]);
        rx->position += p[3];
        return LINK_PROXY_PENDING;
    }
    if (type == LINK_PROXY_TYPE_END) {
        if (len != 1) return LINK_PROXY_INVALID;
        ack[0] = p[0];
        ack[1] = LINK_PROXY_ACK_INVALID;
        if (!rx->active || p[0] != rx->token || rx->position != rx->length)
            return LINK_PROXY_INVALID;
        rx->active = false;
        const bool valid = link_proxy_crc16(rx->data, rx->length) == rx->expected_crc;
        ack[1] = valid ? LINK_PROXY_ACK_OK : LINK_PROXY_ACK_CRC;
        rx->completed = valid;
        rx->last_token = rx->token;
        return valid ? LINK_PROXY_READY : LINK_PROXY_INVALID;
    }
    return LINK_PROXY_INVALID;
}
