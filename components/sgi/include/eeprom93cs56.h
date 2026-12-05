#pragma once

/*
 * The 93CS56 serial EEPROM (128 x 16, Microwire), from ST's ST93CS56 data
 * sheet (docs/hardware.md [93C56]): S (chip select), C (clock), D (data
 * in), Q (data out), PRE (protect register enable), W (write enable). An
 * instruction is a start bit, a 2-bit opcode and an 8-bit address (A7 not
 * decoded) clocked in on C's rising edges while S is high; READ outputs a
 * dummy 0 and then 16-bit words, MSB first, the address counting on while
 * S stays high; WRITE, PAWRITE (up to four words), WRALL, WEN, WDS, and with
 * PRE high the protect register's PRREAD, PRWRITE, PRCLEAR, PREN, PRDS. A
 * write is self-timed (`write_time` units: Q shows busy, then ready, while
 * S is high).
 *
 * No machine here: the pins are given as levels with the machine's time.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t *words;                /* the 128 words (the machine's to keep) */
    uint64_t write_time;            /* a write's self-timed cycle, time units */
    /* pins */
    bool s, c, d, pre, w;
    bool q;                         /* Q as driven (true while not driven: see eeprom93cs56_q()) */
    bool q_driven;
    /* the instruction under way */
    int state;
    uint32_t shift;                 /* bits clocked in */
    int nbits;
    uint8_t op, addr;
    bool pre_at_start;              /* PRE as the start bit came */
    uint16_t out;                   /* the word being shifted out */
    int out_bits;
    uint16_t page[4];
    int page_n;
    /* the chip's state */
    bool wen;                       /* writes enabled (WEN; off at power-on) */
    bool pren;                      /* the last instruction was PREN */
    uint8_t protect;                /* the protect register: the first protected word */
    bool protect_flag;              /* 1: cleared (nothing protected) */
    bool otp;                       /* PRDS done: the protect register fixed */
    uint64_t busy_until;
    bool changed;                   /* words written since the machine last looked */
} eeprom93cs56_t;

void eeprom93cs56_init(eeprom93cs56_t *e, uint16_t words[128], uint64_t write_time);
/* The pins' levels at time `now` (C's rising edge clocks) */
void eeprom93cs56_pins(eeprom93cs56_t *e, bool s, bool c, bool d, bool pre, bool w, uint64_t now);
/* Q at time `now` (not driven: reads high) */
bool eeprom93cs56_q(eeprom93cs56_t *e, uint64_t now);
