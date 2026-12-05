#pragma once

/*
 * The SEEQ 8003 Ethernet Data Link Controller, from SEEQ's 1990 data book
 * (docs/hardware.md [SEEQ]): eight byte registers (0-5 the station address,
 * write only; 6 the receive command / status, 7 the transmit command /
 * status), the status registers' Old/New bit (set by a read and at reset,
 * cleared when new status is loaded; a receive status with unread status
 * for a frame of interest is write-protected), the interrupt (a status bit
 * whose command bit enables it, until that status register is read).
 *
 * The frames themselves are the host's: frame_sent() loads the transmit
 * status of a frame the HPC gave it (on a segment with no other station: no
 * collision, sent); no frame is ever received (no other station sends).
 */
#include <stdbool.h>
#include <stdint.h>

#define SEEQ_TXSTAT_GOOD    0x08
#define SEEQ_OLDNEW         0x80

typedef struct {
    uint8_t station[6];
    uint8_t rx_cmd, tx_cmd;
    uint8_t rx_status, tx_status;
    bool tx_int, rx_int;            /* the INT line's two causes */
} seeq8003_t;

void seeq8003_reset(seeq8003_t *s);
uint8_t seeq8003_read(seeq8003_t *s, int reg);
void seeq8003_write(seeq8003_t *s, int reg, uint8_t v);
/* A frame went out: its transmit status loaded */
void seeq8003_frame_sent(seeq8003_t *s, uint8_t status);
static inline bool seeq8003_int(const seeq8003_t *s)
{
    return s->tx_int || s->rx_int;
}
