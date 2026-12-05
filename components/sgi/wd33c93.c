/*
 * The WD33C93A (wd33c93.h), from WD's data sheet: the register map (6.1),
 * the auxiliary status register (6.2.1), the address register's counting
 * (6.2.2), the timeout period (6.2.5: register = Tper(ms) x Fclk(MHz) / 80),
 * the SCSI status codes (6.2.19), the reset conditions (6.3), the command
 * list and the states each command is valid in (7.1).
 */
#include <string.h>
#include "wd33c93.h"

enum {
    R_OWNID = 0x00, R_CONTROL = 0x01, R_TIMEOUT = 0x02, R_TSECT = 0x03, R_THEADS = 0x04, R_TCYL = 0x05,
    R_LADDR = 0x07, R_SECTOR = 0x0B, R_HEAD = 0x0C, R_CYL = 0x0D, R_LUN = 0x0F, R_PHASE = 0x10,
    R_STATUS = 0x17, R_COMMAND = 0x18, R_DATA = 0x19, R_ASR = 0x1F,
};

/* A command's time to be interpreted (ours: the data sheet gives none) */
#define CMD_US          4

static void set_irq(wd33c93_t *w, bool on)
{
    if (w->intr != on) {
        w->intr = on;
        if (w->cfg.irq) {
            w->cfg.irq(w->cfg.ctx, on);
        }
    }
}

static void finish(wd33c93_t *w)
{
    w->status = w->done_status;
    w->done_at = UINT64_MAX;
    w->busy = w->cip = false;
    set_irq(w, true);
}

void wd33c93_sync(wd33c93_t *w, uint64_t now)
{
    if (now >= w->done_at) {
        finish(w);
    }
}

uint64_t wd33c93_next_event(const wd33c93_t *w)
{
    return w->done_at;
}

void wd33c93_init(wd33c93_t *w, const wd33c93_config_t *cfg)
{
    memset(w, 0, sizeof(*w));
    w->cfg = *cfg;
    w->done_at = UINT64_MAX;
}

void wd33c93_reset(wd33c93_t *w, uint64_t now)
{
    (void)now;
    w->reg[R_OWNID] = 0;                                /* (01-15 Hex and the command register kept) */
    w->reg[0x16] &= 0x0F;
    w->eaf = false;
    w->lci = w->busy = w->cip = false;
    w->done_at = UINT64_MAX;
    w->done_status = 0x00;
    finish(w);                                          /* INT when the reset is done */
}

static uint64_t later(const wd33c93_t *w, uint64_t now, uint64_t us)
{
    return now + us * (w->cfg.time_hz / 1000000u);
}

static void command(wd33c93_t *w, uint8_t cmd, uint64_t now)
{
    if (w->intr || w->cip) {
        w->lci = true;                                  /* ignored: the status must be read first */
        return;
    }
    if (w->busy && (cmd & 0x7F) != 0x01 && (cmd & 0x7F) != 0x00) {
        w->lci = true;                                  /* a Level II command under way */
        return;
    }
    w->lci = false;
    w->reg[R_COMMAND] = cmd;
    w->cip = true;
    w->done_at = later(w, now, CMD_US);
    switch (cmd & 0x7F) {
    case 0x00:                                          /* Reset */
        w->eaf = (w->reg[R_OWNID] & 0x08) != 0;
        memset(&w->reg[R_CONTROL], 0, 0x16);            /* 01-16 Hex */
        w->reg[R_COMMAND] = 0;
        w->busy = false;
        w->done_status = w->eaf ? 0x01 : 0x00;
        break;
    case 0x01:                                          /* Abort: a selection under way stops */
        if (w->busy) {
            w->done_status = 0x22;
        } else {
            w->cip = false;
            w->done_at = UINT64_MAX;
        }
        break;
    case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: {
        /* (re)selection: no target answers. The timeout period register:
           its value x 80 / Fclk(MHz) milliseconds; 0: no timeout */
        uint32_t t = w->reg[R_TIMEOUT];
        w->busy = true;
        w->cip = false;
        w->done_status = 0x42;
        if (t == 0) {
            w->done_at = UINT64_MAX;
        } else {
            uint64_t us = (uint64_t)t * 80u * 1000u / (w->cfg.clock_hz / 1000000u);
            w->done_at = later(w, now, us);
        }
        if ((cmd & 0x7F) >= 0x08 && (cmd & 0x7F) <= 0x09) {
            w->reg[R_PHASE] = 0x00;                     /* (the command phase register: no progress) */
        }
        break;
    }
    case 0x0C:                                          /* Wait-For-Select-And-Receive: nobody selects us */
        w->busy = true;
        w->cip = false;
        w->done_at = UINT64_MAX;
        break;
    case 0x0F:                                          /* Set IDI: no interrupt */
        w->cip = false;
        w->done_at = UINT64_MAX;
        break;
    case 0x18: {                                        /* Translate Address */
        uint32_t spt = w->reg[R_TSECT], heads = w->reg[R_THEADS];
        uint32_t cyls = (uint32_t)w->reg[R_TCYL] << 8 | w->reg[R_TCYL + 1];
        uint32_t la = (uint32_t)w->reg[R_LADDR] << 24 | (uint32_t)w->reg[R_LADDR + 1] << 16 |
                      (uint32_t)w->reg[R_LADDR + 2] << 8 | w->reg[R_LADDR + 3];
        if (spt == 0 || heads == 0 || la / (spt * heads) >= cyls) {
            w->done_status = 0x45;
        } else {
            uint32_t cyl = la / (spt * heads), rem = la % (spt * heads);
            w->reg[R_SECTOR] = (uint8_t)(rem % spt);
            w->reg[R_HEAD] = (uint8_t)(rem / spt);
            w->reg[R_CYL] = (uint8_t)(cyl >> 8);
            w->reg[R_CYL + 1] = (uint8_t)cyl;
            w->done_status = 0x15;
        }
        break;
    }
    default:                                            /* a target's or initiator's command, disconnected */
        w->done_status = 0x40;
        break;
    }
}

uint8_t wd33c93_read(wd33c93_t *w, int a0, uint64_t now)
{
    wd33c93_sync(w, now);
    uint8_t r = a0 ? w->addr : R_ASR;
    uint8_t v;
    switch (r) {
    case R_ASR:
        v = (uint8_t)((w->intr ? 0x80 : 0) | (w->lci ? 0x40 : 0) | (w->busy ? 0x20 : 0) | (w->cip ? 0x10 : 0));
        break;
    case R_STATUS:
        v = w->status;
        set_irq(w, false);                              /* reading the status clears INTRQ */
        break;
    case R_DATA:
        v = 0;                                          /* (no information transfer) */
        break;
    case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E:
        v = 0xFF;                                       /* an undefined register: all ones */
        break;
    default:
        v = w->reg[r & 0x1F];
        break;
    }
    if (a0 && r != R_ASR && r != R_COMMAND && r != R_DATA) {
        w->addr = (uint8_t)((w->addr + 1) & 0x1F);
    }
    return v;
}

void wd33c93_write(wd33c93_t *w, int a0, uint8_t v, uint64_t now)
{
    wd33c93_sync(w, now);
    if (!a0) {
        w->addr = v & 0x1F;
        return;
    }
    uint8_t r = w->addr;
    switch (r) {
    case R_COMMAND:
        command(w, v, now);
        break;
    case R_STATUS: case R_ASR: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E:
        break;                                          /* (read only, undefined) */
    case R_DATA:
        break;                                          /* (no information transfer) */
    default:
        w->reg[r] = v;
        break;
    }
    if (r != R_ASR && r != R_COMMAND && r != R_DATA) {
        w->addr = (uint8_t)((w->addr + 1) & 0x1F);
    }
}
