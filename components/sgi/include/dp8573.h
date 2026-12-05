#pragma once

/*
 * The National DP8573A real-time clock, from its data sheet (docs/hardware.md
 * [DP]): 32 byte registers (A4-A0), the main status register's register
 * select (RS) switching addresses 1-4 between two blocks; the BCD counters
 * from 1/100 s to years and the day of the week, the 12/24-hour mode and the
 * leap year counter, start/stop, the periodic flags (set at each rollover,
 * cleared by reading), the time save RAM (following the clock while its
 * enable bit is set, frozen when it's cleared), the compare RAM and the RAM
 * bytes, the oscillator fail flag.
 *
 * Not here: the interrupt output (the IP12's wiring of INTR and MFO isn't
 * documented; the status bits are kept), alarms (the compare RAM is RAM),
 * power failure and the battery switch-over, test mode's effects.
 *
 * Time is the machine's (`hz` units a second); the counters start from a
 * Unix time the machine gives (the battery kept the clock running).
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t hz;                    /* the machine's time units a second */
    uint8_t ram[32];                /* the registers as stored (counters in BCD) */
    uint8_t page1[5];               /* the RS = 1 block's addresses 1-4 */
    uint8_t pfr;                    /* the periodic flags (D5-D0) and test mode (D7) */
    bool osc_fail;                  /* the periodic flag register's D6 as read */
    bool running;                   /* the real time mode register's start bit */
    uint64_t base;                  /* the time the counters last caught up with */
    uint64_t frac;                  /* time units past the last 1/100 s, at base */
} dp8573_t;

/* Power on with the counters at a Unix time (UTC as local time), the clock
 * running (a battery-backed clock that kept time) or stopped and flagged as
 * an oscillator failure (epoch < 0: a new clock). `year_base`: the year the
 * year counter's 0 stands for (the IP12's IRIX: 1940)
 */
void dp8573_init(dp8573_t *c, uint64_t hz, int64_t epoch, int year_base, uint64_t now);
uint8_t dp8573_read(dp8573_t *c, int reg, uint64_t now);
void dp8573_write(dp8573_t *c, int reg, uint8_t v, uint64_t now);
