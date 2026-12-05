#pragma once

/*
 * The Western Digital WD33C93A SCSI bus interface controller, from WD's data
 * sheet (Nov 1990; docs/hardware.md [WD]), as far as a bus without targets
 * needs: indirect addressing (A0 = 0: the address register written, the
 * auxiliary status read; A0 = 1: the register addressed, which then counts
 * on except at the auxiliary status, command and data registers), the
 * registers, the hardware reset and the Reset command (status 0x00, or 0x01
 * with advanced features), the interrupt (INT, the SCSI status register's
 * read clearing it), a command written while INT or CIP is set ignored
 * (LCI), selection (the Select and Select-and-Transfer commands) timing out
 * after the timeout period register's time with nobody answering (0x42),
 * Abort during a selection (0x22), Translate Address, the target and
 * initiator commands refused while disconnected (0x40).
 *
 * Not here (phase 5): SCSI targets, information transfer, the FIFO and DMA,
 * reselection, being selected (Wait-For-Select waits for good).
 *
 * No machine here: time is the machine's (`time_hz` units a second).
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t clock_hz;              /* the CLK pin's frequency (the selection timeout counts it) */
    uint32_t time_hz;               /* the machine's time units a second */
    void *ctx;
    void (*irq)(void *ctx, bool on);    /* INTRQ (asserted: on) */
} wd33c93_config_t;

typedef struct {
    wd33c93_config_t cfg;
    uint8_t reg[32];
    uint8_t addr;                   /* the address register */
    uint8_t status;                 /* the SCSI status register */
    bool intr, lci, busy, cip, eaf;
    uint8_t done_status;            /* what the command under way will give */
    uint64_t done_at;               /* when (UINT64_MAX: nothing under way) */
} wd33c93_t;

void wd33c93_init(wd33c93_t *w, const wd33c93_config_t *cfg);
/* The MR- pin pulsed: a hardware reset (INT set when it's done) */
void wd33c93_reset(wd33c93_t *w, uint64_t now);
/* A host access, A0 = 0 or 1 */
uint8_t wd33c93_read(wd33c93_t *w, int a0, uint64_t now);
void wd33c93_write(wd33c93_t *w, int a0, uint8_t v, uint64_t now);
void wd33c93_sync(wd33c93_t *w, uint64_t now);
uint64_t wd33c93_next_event(const wd33c93_t *w);
