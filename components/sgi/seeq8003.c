/*
 * The SEEQ 8003 (seeq8003.h), from SEEQ's data book: the register map
 * ("Internal Register Addressing"), the transmit and receive command and
 * status formats, the Old/New status bit, the interrupt rules.
 */
#include <string.h>
#include "seeq8003.h"

void seeq8003_reset(seeq8003_t *s)
{
    /* "All bits of the Transmit Command Register are cleared upon chip
       reset"; the status registers' Old/New set, their other bits cleared */
    s->tx_cmd = s->rx_cmd = 0;
    s->tx_status = s->rx_status = SEEQ_OLDNEW;
    s->tx_int = s->rx_int = false;
}

uint8_t seeq8003_read(seeq8003_t *s, int reg)
{
    uint8_t v;
    switch (reg & 7) {
    case 6:
        v = s->rx_status;
        s->rx_status |= SEEQ_OLDNEW;
        s->rx_int = false;
        return v;
    case 7:
        v = s->tx_status;
        s->tx_status |= SEEQ_OLDNEW;
        s->tx_int = false;
        return v;
    default:
        return 0xFF;                                    /* (write only: the status bus undriven; ours, all ones) */
    }
}

void seeq8003_write(seeq8003_t *s, int reg, uint8_t v)
{
    switch (reg & 7) {
    case 6:
        s->rx_cmd = v;
        break;
    case 7:
        s->tx_cmd = v;
        break;
    default:
        s->station[reg & 7] = v;
        break;
    }
}

void seeq8003_frame_sent(seeq8003_t *s, uint8_t status)
{
    s->tx_status = status & 0x0F;                       /* (Old/New cleared: new status) */
    if (s->tx_status & s->tx_cmd & 0x0F) {
        s->tx_int = true;
    }
}

bool seeq8003_accepts(const seeq8003_t *s, const uint8_t dst[6])
{
    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    switch (s->rx_cmd >> 6) {
    case 0:
        return false;                                   /* the receiver off */
    case 1:
        return true;                                    /* every frame */
    default:
        if (!memcmp(dst, s->station, 6) || !memcmp(dst, bcast, 6)) {
            return true;
        }
        return (dst[0] & 1) && (s->rx_cmd >> 6) == 3;   /* (multicast: the first bit) */
    }
}

void seeq8003_frame_received(seeq8003_t *s, uint8_t status)
{
    s->rx_status = (uint8_t)((status & 0x3F) | SEEQ_OLDNEW);
}
