#pragma once

/*
 * Zilog's Z85130 ESCC, the IRIS Indigo's two DUARTs: esp32emu's Z8530 (the
 * NMOS part, z8530.h) and what the ESCC adds that the Indigo's software
 * uses, from Zilog's Z85230 ESCC manual (the Z85130 is that part's family):
 *
 * - WR7' (written through WR15 bit 0) and its extended read (WR7' bit 6:
 *   RR4, RR5 read WR4, WR5; RR9 WR3; RR11 WR10; RR14 WR7'), which is how the
 *   PROM's DUART test and IRIX's sduart driver tell an ESCC from a Z8530
 *   (the PROM: "Z8530 IS BEING USED INSTEAD OF Z85130");
 * - the four-byte transmit FIFO (IRIX fills it on an ESCC): the core's
 *   buffer the FIFO's exit, three more entries here; RR0's TBE set while
 *   the FIFO's entry is free; the transmit interrupt when the FIFO is
 *   completely empty (WR7' bit 5, set by a reset) or whenever its top entry
 *   frees (bit 5 clear);
 * - local loopback (WR14 bit 4: "the internal transmit data is tied to the
 *   internal receive data and RxD is ignored"), which the PROM's DUART test
 *   runs on the mouse's channel.
 *
 * Not here: the eight-byte receive FIFO (the core's three; WR7' bit 3's
 * half-full interrupt), the ESCC's DMA and SDLC additions (WR7' bits 0-2,
 * 4).
 *
 * No machine here, as the core: time in the machine's units.
 */
#include <stdbool.h>
#include <stdint.h>
#include "z8530.h"

#define ESCC_TXQ    3               /* the transmit FIFO's entries besides the core's buffer */
#define ESCC_LOOPQ  8

typedef struct {
    z8530_t z;                      /* the core (its channels' wr[], ptr and receiver are read here) */
    void (*tx)(void *ctx, int channel, uint8_t byte);   /* the machine's: a character out on a line */
    void (*irq)(void *ctx, bool on);                     /* the machine's: /INT */
    void *ctx;
    uint8_t wr7p[2];                /* WR7' by channel (Z8530_A, Z8530_B) */
    uint8_t txq[2][ESCC_TXQ];       /* the transmit FIFO behind the core's buffer */
    uint8_t txn[2];
    uint8_t loop[2][ESCC_LOOPQ];    /* characters sent in local loopback, for the channel's receiver */
    uint8_t loopn[2];
} escc_t;

/* As z8530_init(); cfg's tx and irq are the machine's (tx: characters that
 * leave the chip)
 */
void escc_init(escc_t *e, const z8530_config_t *cfg);
void escc_reset(escc_t *e, uint64_t now);
uint8_t escc_read(escc_t *e, int channel, bool data, uint64_t now);
void escc_write(escc_t *e, int channel, bool data, uint8_t v, uint64_t now);
void escc_sync(escc_t *e, uint64_t now);
uint64_t escc_next_event(const escc_t *e);
/* A character from the line (lost in local loopback: RxD is ignored, true
 * all the same); false if the core's queue is full
 */
bool escc_receive(escc_t *e, int channel, uint8_t byte, uint64_t now);
void escc_set_lines(escc_t *e, int channel, bool dcd, bool cts, bool brk, uint64_t now);
static inline bool escc_loopback(const escc_t *e, int channel)
{
    return (e->z.ch[channel & 1].wr[14] & 0x10) != 0;
}
/* The receiver is enabled (WR3 bit 0) and not in local loopback: what a
 * device on the line reaches
 */
static inline bool escc_listening(const escc_t *e, int channel)
{
    return (e->z.ch[channel & 1].wr[3] & 0x01) && !escc_loopback(e, channel);
}
/* Nothing waits for the channel's receiver (the core's queue empty) */
static inline bool escc_rx_idle(const escc_t *e, int channel)
{
    const z8530_channel_t *c = &e->z.ch[channel & 1];
    return c->rx_head == c->rx_tail;
}
