#pragma once

/*
 * The Intel 8254 programmable interval timer, from Intel's data sheet
 * (docs/hardware.md [PIT]): three 16-bit counters and a control word; the
 * six modes, binary or BCD counting, LSB/MSB/both reads and writes, the
 * counter latch and read-back commands, the status byte, null count.
 *
 * No machine here: time is the machine's (any unit). A counter's CLK is a
 * steady clock (a falling edge every `period` units from time 0) or another
 * counter's OUT (its falling edges: the SGI machines clock counters 0 and 1
 * from counter 2). The counters aren't stepped: a counter's state at a time
 * is worked out from the pulses its CLK has given since its count was
 * loaded, so reads and the next OUT edge cost the same whatever the rate.
 *
 * GATE is tied high (the IP12's wiring, as far as anyone documents it): no
 * triggers, so modes 1 and 5 never start (OUT stays high), and modes 2 and
 * 3 are never resynchronised.
 */
#include <stdbool.h>
#include <stdint.h>

#define PIT8254_STEADY  (-1)

typedef struct {
    int src;                        /* PIT8254_STEADY, or the counter (0-2) whose OUT clocks this one */
    uint64_t period;                /* time units a pulse of the steady clock */
} pit8254_clock_t;

/* A stretch of counting from one count: k = the pulse - begin + k0 */
typedef struct {
    uint8_t mode;
    uint32_t n;                     /* the count (1..65536, 1..10000 in BCD) */
    uint64_t begin;                 /* the pulse that loaded it */
    uint32_t k0;                    /* where in its sequence it begins (mode 3's low half) */
} pit8254_seg_t;

typedef struct {
    uint8_t cw;                     /* the control word's RW, mode and BCD bits (5:0) */
    bool cw_written;
    bool lsb_written;               /* the first of a two-byte count is in (the MSB is next) */
    bool read_msb;                  /* a two-byte read: the MSB is next */
    uint8_t cr_lsb;
    uint16_t cr;                    /* the count register as written (BCD in BCD mode) */
    bool null_count;
    bool ol_valid;                  /* the output latch holds a latched count */
    uint16_t ol;
    bool status_valid;              /* ... a latched status (read first) */
    uint8_t status;
    /* counting */
    bool run;                       /* seg holds (from seg.begin; before it OUT is `level`) */
    pit8254_seg_t seg;
    bool pend;                      /* modes 2, 3: a new count from next.begin */
    pit8254_seg_t next;
    uint32_t frozen;                /* the counting element while it doesn't count (binary) */
    bool level;                     /* OUT before seg.begin (or while not running) */
    uint64_t falls, rises;          /* OUT's edges folded in (past stretches, writes) */
} pit8254_counter_t;

typedef struct {
    pit8254_clock_t clock[3];
    pit8254_counter_t c[3];
} pit8254_t;

void pit8254_init(pit8254_t *p, const pit8254_clock_t clock[3]);
/* An access: A1:A0 (0-2 the counters, 3 the control word), at time t */
uint8_t pit8254_read(pit8254_t *p, int port, uint64_t t);
void pit8254_write(pit8254_t *p, int port, uint8_t v, uint64_t t);
/* A counter's OUT at time t, and its rising edges since power-on */
bool pit8254_out(const pit8254_t *p, int counter, uint64_t t);
uint64_t pit8254_rises(const pit8254_t *p, int counter, uint64_t t);
/* The first time after t at which the counter's OUT rises (UINT64_MAX: none
 * planned)
 */
uint64_t pit8254_next_rise(const pit8254_t *p, int counter, uint64_t t);
