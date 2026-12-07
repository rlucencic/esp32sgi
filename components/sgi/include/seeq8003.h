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
 * status of a frame the HPC gave it (no collision: sent); accepts() is the
 * receiver's address match (the receive command's match mode, bits 7:6: 0
 * the receiver off, 1 every frame, 2 the station's address or broadcast, 3
 * also multicast), frame_received() loads a frame's receive status.
 */
#include <stdbool.h>
#include <stdint.h>

#define SEEQ_TXSTAT_GOOD    0x08
#define SEEQ_RXSTAT_EOF     0x10            /* end of frame */
#define SEEQ_RXSTAT_GOOD    0x20            /* a good frame */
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
/* A frame went out: its transmit status loaded (the HPC then reads it:
 * ip12.c) */
void seeq8003_frame_sent(seeq8003_t *s, uint8_t status);
/* Whether the receiver takes a frame for this destination address */
bool seeq8003_accepts(const seeq8003_t *s, const uint8_t dst[6]);
/* A frame came in: its receive status loaded and read at once (the HPC
 * reads it at each frame's end to write it after the frame in memory: so
 * the register never holds unread status, which would discard the next
 * frame, and the chip's own receive interrupt ends there; ours, from how
 * HPC1.5 leaves the status byte) */
void seeq8003_frame_received(seeq8003_t *s, uint8_t status);
static inline bool seeq8003_int(const seeq8003_t *s)
{
    return s->tx_int || s->rx_int;
}
