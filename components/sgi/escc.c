/*
 * The Z85130 ESCC (escc.h): esp32emu's Z8530 with WR7', the extended
 * reads, the transmit FIFO and local loopback, from Zilog's Z85230 ESCC
 * manual.
 */
#include <string.h>
#include "escc.h"

/* The core's callbacks: a character it sent, its /INT */
static void core_tx(void *ctx, int ch, uint8_t byte)
{
    escc_t *e = ctx;
    if (escc_loopback(e, ch)) {                         /* into the channel's own receiver (after the core returns) */
        if (e->loopn[ch] < ESCC_LOOPQ) {
            e->loop[ch][e->loopn[ch]++] = byte;
        }
        return;
    }
    if (e->tx) {
        e->tx(e->ctx, ch, byte);
    }
}

static void core_irq(void *ctx, bool on)
{
    escc_t *e = ctx;
    if (e->irq) {
        e->irq(e->ctx, on);
    }
}

/* After the core moved on: the loopback characters into their receivers;
 * the transmit FIFO's next entry into the core's buffer as it frees (the
 * core then starts it at once if its shift register is idle), the
 * transmit interrupt held back while entries remain when WR7' bit 5 asks
 * for an empty FIFO, raised as each entry moves on when it doesn't
 */
static void after(escc_t *e, uint64_t now)
{
    for (int ch = 0; ch < 2; ch++) {
        z8530_channel_t *c = &e->z.ch[ch];
        for (int i = 0; i < e->loopn[ch]; i++) {
            z8530_receive(&e->z, ch, e->loop[ch][i], now);
        }
        e->loopn[ch] = 0;
        bool moved = false;
        while (e->txn[ch] && !c->tx_full) {
            uint8_t b = e->txq[ch][0];
            memmove(e->txq[ch], e->txq[ch] + 1, ESCC_TXQ - 1);
            e->txn[ch]--;
            z8530_write(&e->z, ch, true, b, now);      /* (clears the core's pending transmit interrupt) */
            moved = true;
        }
        if (moved && !(e->wr7p[ch] & 0x20) && (c->wr[1] & 0x02)) {
            c->tx_ip = true;                            /* the FIFO's top entry freed: TBE's interrupt */
            z8530_sync(&e->z, now);                     /* (the core updates /INT) */
        }
    }
}

void escc_init(escc_t *e, const z8530_config_t *cfg)
{
    memset(e, 0, sizeof(*e));
    e->tx = cfg->tx;
    e->irq = cfg->irq;
    e->ctx = cfg->ctx;
    z8530_config_t core = *cfg;
    core.tx = core_tx;
    core.irq = core_irq;
    core.ctx = e;
    z8530_init(&e->z, &core);
    escc_reset(e, 0);
}

static void channel_reset(escc_t *e, int ch)
{
    e->wr7p[ch] = 0x20;                                 /* "WR7' D5 = 1 after a hardware or channel reset" */
    e->txn[ch] = 0;                                     /* "... flush the transmit FIFO" */
    e->loopn[ch] = 0;
}

void escc_reset(escc_t *e, uint64_t now)
{
    z8530_reset(&e->z, now);
    channel_reset(e, Z8530_A);
    channel_reset(e, Z8530_B);
}

uint8_t escc_read(escc_t *e, int ch, bool data, uint64_t now)
{
    ch &= 1;
    z8530_channel_t *c = &e->z.ch[ch];
    if (!data) {
        int reg = c->ptr, r = -1;
        if (e->wr7p[ch] & 0x40) {                       /* the extended reads */
            switch (reg) {
            case 4: r = c->wr[4]; break;
            case 5: r = c->wr[5]; break;
            case 9: r = c->wr[3]; break;
            case 11: r = c->wr[10]; break;
            case 14: r = e->wr7p[ch]; break;
            default: break;
            }
        }
        if (r >= 0) {
            c->ptr = 0;
            return (uint8_t)r;
        }
        uint8_t v = z8530_read(&e->z, ch, false, now);
        if ((reg == 0 || reg == 4) && e->txn[ch] < ESCC_TXQ) {
            v |= 0x04;                                  /* TBE: the FIFO's entry is free */
        }
        if ((reg == 1 || reg == 5) && e->txn[ch]) {
            v &= (uint8_t)~0x01;                        /* All Sent: not while the FIFO holds any */
        }
        after(e, now);
        return v;
    }
    uint8_t v = z8530_read(&e->z, ch, true, now);
    after(e, now);
    return v;
}

void escc_write(escc_t *e, int ch, bool data, uint8_t v, uint64_t now)
{
    ch &= 1;
    z8530_channel_t *c = &e->z.ch[ch];
    if (data) {
        z8530_sync(&e->z, now);
        after(e, now);
        if (!c->tx_full && !e->txn[ch]) {
            z8530_write(&e->z, ch, true, v, now);
        } else if (e->txn[ch] < ESCC_TXQ) {
            e->txq[ch][e->txn[ch]++] = v;               /* (a write to a full FIFO is lost) */
            c->tx_ip = false;                           /* (written: the interrupt is answered) */
            z8530_sync(&e->z, now);
        }
        after(e, now);
        return;
    }
    int reg = c->ptr;
    if (reg == 7 && (c->wr[15] & 0x01)) {               /* WR15 bit 0: writes to 7 go to WR7' */
        e->wr7p[ch] = v;
        c->ptr = 0;
        return;
    }
    if (reg == 9) {
        switch (v >> 6) {
        case 1: channel_reset(e, Z8530_B); break;
        case 2: channel_reset(e, Z8530_A); break;
        case 3: channel_reset(e, Z8530_A); channel_reset(e, Z8530_B); break;
        default: break;
        }
    }
    z8530_write(&e->z, ch, false, v, now);
    after(e, now);
}

void escc_sync(escc_t *e, uint64_t now)
{
    z8530_sync(&e->z, now);
    after(e, now);
}

uint64_t escc_next_event(const escc_t *e)
{
    return z8530_next_event(&e->z);
}

bool escc_receive(escc_t *e, int ch, uint8_t byte, uint64_t now)
{
    if (escc_loopback(e, ch)) {
        return true;                                    /* (RxD ignored: the character is lost) */
    }
    bool ok = z8530_receive(&e->z, ch & 1, byte, now);
    after(e, now);
    return ok;
}

void escc_set_lines(escc_t *e, int ch, bool dcd, bool cts, bool brk, uint64_t now)
{
    z8530_set_lines(&e->z, ch & 1, dcd, cts, brk, now);
    after(e, now);
}
