/*
 * The IP12's chips on their own, against their data sheets: the 8254 (its
 * modes' counts and OUT, a cascade, latches and read-back, BCD, formats, a
 * count changed while counting), the DP8573A (counting and rollovers, the
 * stopped clock, the time save RAM, the periodic flags, a new clock's
 * oscillator fail flag), the 93CS56 (its Microwire instructions, write
 * enable, the busy/ready status, page writes, the protect register), the
 * WD33C93A (reset statuses, the selection timeout's time, LCI, the address
 * register's counting, Translate Address; as an initiator on esp32emu's
 * SCSI targets: Select-And-Transfer with DMA, its command phase register,
 * a DMA channel that stops and resumes, a short data phase terminated and
 * resumed, polled I/O through the data register, Select-With-ATN and
 * Transfer Info in every phase, Negate ACK and the bus going free, the data
 * phase direction check), the Z85130 ESCC over esp32emu's Z8530 (WR7' and
 * its extended reads, the transmit FIFO and its two interrupt modes, local
 * loopback), the keyboard (keyboard(7)'s control bytes, the configuration
 * answer, key codes, auto-repeat, HID usages) and the mouse (mouse(7)'s
 * blocks), LG1 (REX's registers as the PROM's register test reads them,
 * the revision, the VC1's register widths and RAM, the Bt479's palette
 * through the latch, fills, copies, glyph rows, logic ops, the write mask,
 * the picture).
 *
 *   build/chips_test
 */
#include <stdio.h>
#include <string.h>
#include "pit8254.h"
#include "dp8573.h"
#include "eeprom93cs56.h"
#include "wd33c93.h"
#include "escc.h"
#include "sgikbd.h"
#include "lg1.h"
#include <stdlib.h>

static int s_failed, s_checks;

static void check_(bool ok, const char *what, long got, long want)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("  FAILED: %s: got %ld (0x%lX), want %ld (0x%lX)\n", what, got, got, want, want);
    }
}

#define CHECK(what, got, want) do { long g_ = (long)(got), w_ = (long)(want); check_(g_ == w_, what, g_, w_); } while (0)

/* ---- 8254 ---- */

static pit8254_t s_pit;

/* A counter's count through the latch command, two-byte format */
static unsigned latched(int c, uint64_t t)
{
    pit8254_write(&s_pit, 3, (uint8_t)(c << 6), t);
    unsigned lo = pit8254_read(&s_pit, c, t);
    return lo | (unsigned)pit8254_read(&s_pit, c, t) << 8;
}

static void program(int c, int mode, unsigned n, uint64_t t)
{
    pit8254_write(&s_pit, 3, (uint8_t)(c << 6 | 0x30 | mode << 1), t);
    pit8254_write(&s_pit, c, (uint8_t)n, t);
    pit8254_write(&s_pit, c, (uint8_t)(n >> 8), t);
}

static void test_pit(void)
{
    /* counter 2: a pulse every 10 units; 0 and 1 from its OUT */
    const pit8254_clock_t clk[3] = { { .src = 2 }, { .src = 2 }, { .src = PIT8254_STEADY, .period = 10 } };
    pit8254_init(&s_pit, clk);

    /* mode 2, 5: loaded at the next pulse (10), 5 4 3 2 1 (OUT low), 5 ... */
    program(2, 2, 5, 3);
    CHECK("mode 2: OUT high after the control word", pit8254_out(&s_pit, 2, 5), 1);
    CHECK("mode 2: the count at its load", latched(2, 10), 5);
    CHECK("mode 2: one pulse later", latched(2, 25), 4);
    CHECK("mode 2: at 1", latched(2, 50), 1);
    CHECK("mode 2: OUT low at 1", pit8254_out(&s_pit, 2, 55), 0);
    CHECK("mode 2: reloaded", latched(2, 60), 5);
    CHECK("mode 2: OUT high again", pit8254_out(&s_pit, 2, 60), 1);
    CHECK("mode 2: the next rise after 0", pit8254_next_rise(&s_pit, 2, 0), 60);
    CHECK("mode 2: rises by 1000", pit8254_rises(&s_pit, 2, 1000), (1000 / 10 - 0) / 5);
    /* a count written while counting: from the end of the cycle */
    program(2, 2, 5, 3);                                /* (back to a known phase: loads at 10) */
    pit8254_write(&s_pit, 2, 8, 33);
    pit8254_write(&s_pit, 2, 0, 33);
    CHECK("mode 2: a new count waits for the cycle's end", latched(2, 50), 1);
    CHECK("mode 2: the new count from the reload", latched(2, 60), 8);
    CHECK("mode 2: and on", latched(2, 130), 1);

    /* the cascade: counter 2 by 5 (a fall every 50), counter 0 mode 2 by 3 */
    program(2, 2, 5, 3);                                /* falls at 50, 100, 150 ... */
    program(0, 2, 3, 3);                                /* loaded at the fall at 50: 3 2 1 3: rises at 200 */
    CHECK("cascade: counter 0 loaded by counter 2's first fall", latched(0, 60), 3);
    CHECK("cascade: counter 0 after two more falls", latched(0, 160), 1);
    CHECK("cascade: counter 0's first rise", pit8254_next_rise(&s_pit, 0, 60), 200);
    CHECK("cascade: its next", pit8254_next_rise(&s_pit, 0, 200), 350);

    /* mode 0: OUT low, high N + 1 pulses after the count, stays high */
    program(1, 0, 3, 203);                              /* counter 1: pulses (counter 2's falls) at 250, 300 ... */
    CHECK("mode 0: OUT low", pit8254_out(&s_pit, 1, 210), 0);
    CHECK("mode 0: still low at 1", pit8254_out(&s_pit, 1, 399), 0);
    CHECK("mode 0: high at the terminal count, N + 1 pulses after the write", pit8254_out(&s_pit, 1, 400), 1);
    CHECK("mode 0: the rise's time", pit8254_next_rise(&s_pit, 1, 210), 400);
    CHECK("mode 0: no other rise", pit8254_next_rise(&s_pit, 1, 400), UINT64_MAX);
    CHECK("mode 0: counting on past 0", latched(1, 450), 0xFFFF);

    /* the latch holds while time passes; read-back status */
    pit8254_init(&s_pit, clk);
    program(2, 2, 100, 0);                              /* loaded at 10 */
    pit8254_write(&s_pit, 3, 0x80, 205);                /* latch counter 2: 100 - 19 */
    unsigned lo = pit8254_read(&s_pit, 2, 900);
    unsigned hi = pit8254_read(&s_pit, 2, 900);
    CHECK("latch: the count when latched", lo | hi << 8, 81);
    pit8254_write(&s_pit, 3, 0xE8, 905);                /* read-back: count and status, counter 2 */
    CHECK("read-back: the status first", pit8254_read(&s_pit, 2, 905), 0x80 | 0x34);
    lo = pit8254_read(&s_pit, 2, 905);
    hi = pit8254_read(&s_pit, 2, 905);
    CHECK("read-back: then the count", lo | hi << 8, 100 - 89 % 100);
    pit8254_write(&s_pit, 3, 0xB4, 910);                /* a control word: null count until loaded */
    pit8254_write(&s_pit, 2, 50, 910);
    pit8254_write(&s_pit, 2, 0, 910);
    pit8254_write(&s_pit, 3, 0xE8 | 0x20, 912);         /* status only */
    CHECK("read-back: null count before the load", pit8254_read(&s_pit, 2, 912) & 0x40, 0x40);
    pit8254_write(&s_pit, 3, 0xE8 | 0x20, 925);
    CHECK("read-back: none after", pit8254_read(&s_pit, 2, 925) & 0x40, 0);

    /* BCD, LSB-only and MSB-only formats, mode 3 */
    pit8254_write(&s_pit, 3, 0xB5, 1000);               /* counter 2, mode 2, BCD */
    pit8254_write(&s_pit, 2, 0x10, 1000);
    pit8254_write(&s_pit, 2, 0x00, 1000);               /* 10 in BCD */
    CHECK("BCD: 10", latched(2, 1010), 0x0010);
    CHECK("BCD: 9", latched(2, 1020), 0x0009);
    pit8254_write(&s_pit, 3, 0x94, 1100);               /* LSB only, mode 2: 7 */
    pit8254_write(&s_pit, 2, 7, 1100);
    pit8254_write(&s_pit, 3, 0x80, 1110);
    CHECK("LSB only: the count", pit8254_read(&s_pit, 2, 1110), 7);
    pit8254_write(&s_pit, 3, 0xA4, 1200);               /* MSB only: 0x0200 */
    pit8254_write(&s_pit, 2, 2, 1200);
    pit8254_write(&s_pit, 3, 0x80, 1210);
    CHECK("MSB only: the count's high byte", pit8254_read(&s_pit, 2, 1210), 2);
    program(2, 3, 4, 1300);                             /* square wave by 4: high 2, low 2 */
    CHECK("mode 3: high", pit8254_out(&s_pit, 2, 1315), 1);
    CHECK("mode 3: low at half", pit8254_out(&s_pit, 2, 1330), 0);
    CHECK("mode 3: high again", pit8254_out(&s_pit, 2, 1350), 1);
    CHECK("mode 3: rises every 4 pulses", pit8254_rises(&s_pit, 2, 1310 + 400) - pit8254_rises(&s_pit, 2, 1310), 10);
    program(2, 3, 5, 1400);                             /* odd: high 3, low 2 */
    CHECK("mode 3, odd: high for 3", pit8254_out(&s_pit, 2, 1430), 1);
    CHECK("mode 3, odd: low after", pit8254_out(&s_pit, 2, 1440), 0);
}

/* ---- DP8573A ---- */

static void test_rtc(void)
{
    dp8573_t c;
    const uint64_t hz = 1000;                           /* (a millisecond a unit) */
    dp8573_init(&c, hz, 1796515199, 1940, 0);           /* 2026-12-05 23:59:59 UTC, a Saturday */
    CHECK("clock: seconds", dp8573_read(&c, 6, 0), 0x59);
    CHECK("clock: hours", dp8573_read(&c, 8, 0), 0x23);
    CHECK("clock: day", dp8573_read(&c, 9, 0), 0x05);
    CHECK("clock: month", dp8573_read(&c, 10, 0), 0x12);
    CHECK("clock: year (from 1940)", dp8573_read(&c, 11, 0), 0x86);
    CHECK("clock: day of week (Sunday 1)", dp8573_read(&c, 14, 0), 7);
    dp8573_read(&c, 3, 0);                              /* (the flags cleared) */
    CHECK("clock: a second on: midnight", dp8573_read(&c, 8, 1000), 0x00);
    CHECK("clock: the next day", dp8573_read(&c, 9, 1000), 0x06);
    CHECK("clock: Sunday", dp8573_read(&c, 14, 1000), 1);
    CHECK("clock: the periodic flags set (min, 10 s, s, 100 ms, 10 ms, 1 ms)", dp8573_read(&c, 3, 1000) & 0x3F, 0x3F);
    CHECK("clock: and cleared by the read", dp8573_read(&c, 3, 1000) & 0x3F, 0);
    CHECK("clock: hundredths", dp8573_read(&c, 5, 1250), 0x25);
    /* stop, set, start */
    dp8573_write(&c, 0, 0x40, 2000);                    /* RS = 1 */
    uint8_t rtmr = dp8573_read(&c, 1, 2000);
    dp8573_write(&c, 1, rtmr & ~0x08, 2000);            /* stopped */
    dp8573_write(&c, 0, 0x00, 2000);
    dp8573_write(&c, 6, 0x30, 2000);
    CHECK("clock: stopped", dp8573_read(&c, 6, 9000), 0x30);
    dp8573_write(&c, 0, 0x40, 9000);
    dp8573_write(&c, 1, rtmr, 9000);
    dp8573_write(&c, 0, 0x00, 9000);
    CHECK("clock: started again", dp8573_read(&c, 6, 11000), 0x32);
    /* the time save RAM: follows, then frozen */
    dp8573_write(&c, 4, 0x80, 11000);
    CHECK("clock: time save follows", dp8573_read(&c, 0x19, 12000), 0x33);
    dp8573_write(&c, 4, 0x00, 12000);
    CHECK("clock: time save frozen", dp8573_read(&c, 0x19, 20000), 0x33);
    CHECK("clock: RAM", (dp8573_write(&c, 0x1E, 0xA5, 20000), dp8573_read(&c, 0x1E, 20000)), 0xA5);
    /* February 29th while the leap year counter is 0 */
    dp8573_t l;
    dp8573_init(&l, hz, 1709251199, 1940, 0);           /* 2024-02-29 23:59:59 */
    CHECK("clock: February 29th", dp8573_read(&l, 9, 0), 0x29);
    CHECK("clock: then March 1st", dp8573_read(&l, 10, 1000) << 8 | dp8573_read(&l, 9, 1000), 0x0301);
    /* a new clock: stopped, the oscillator flagged until started */
    dp8573_t n;
    dp8573_init(&n, hz, -1, 1940, 0);
    CHECK("new clock: oscillator failed", dp8573_read(&n, 3, 0) & 0x40, 0x40);
    CHECK("new clock: not counting", dp8573_read(&n, 6, 5000), 0);
    dp8573_write(&n, 0, 0x40, 5000);
    dp8573_write(&n, 1, 0x08, 5000);
    dp8573_write(&n, 0, 0x00, 5000);
    CHECK("new clock: started, the flag cleared", dp8573_read(&n, 3, 5000) & 0x40, 0);
    CHECK("new clock: counting", dp8573_read(&n, 6, 7000), 2);
}

/* ---- 93CS56 ---- */

static eeprom93cs56_t s_ee;
static uint64_t s_t;
static bool s_pre;

static void pins(bool s, bool c, bool d)
{
    eeprom93cs56_pins(&s_ee, s, c, d, s_pre, true, s_t++);
}

/* An instruction: the start bit, 2 opcode bits, 8 address bits (S left high) */
static void instr(unsigned op, unsigned addr)
{
    pins(false, false, false);
    pins(true, false, false);
    unsigned bits = 1u << 10 | op << 8 | (addr & 0xFF);
    for (int i = 10; i >= 0; i--) {
        bool d = (bits >> i) & 1;
        pins(true, false, d);
        pins(true, true, d);
    }
}

static void data_out(uint16_t v)
{
    for (int i = 15; i >= 0; i--) {
        bool d = (v >> i) & 1;
        pins(true, false, d);
        pins(true, true, d);
    }
}

static unsigned read_bits(int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++) {
        pins(true, false, false);
        pins(true, true, false);
        v = v << 1 | eeprom93cs56_q(&s_ee, s_t);
    }
    return v;
}

static unsigned ee_read(unsigned addr)
{
    instr(2, addr);
    unsigned dummy = eeprom93cs56_q(&s_ee, s_t);
    unsigned v = read_bits(16);
    pins(false, false, false);
    return dummy << 16 | v;
}

static void ee_end_write(void)
{
    pins(false, false, false);                          /* S low: the cycle starts */
}

static void test_eeprom(void)
{
    static uint16_t words[128];
    for (int i = 0; i < 128; i++) {
        words[i] = (uint16_t)(0x1100 + i);
    }
    eeprom93cs56_init(&s_ee, words, 50);
    s_t = 0;
    CHECK("93CS56: READ (the dummy 0, the word)", ee_read(5), 0x1105);
    instr(1, 5);                                        /* WRITE before WEN: ignored */
    data_out(0xBEEF);
    ee_end_write();
    CHECK("93CS56: no write before WEN", words[5], 0x1105);
    instr(0, 0xC0);                                     /* WEN */
    pins(false, false, false);
    instr(1, 5);
    data_out(0xBEEF);
    ee_end_write();
    CHECK("93CS56: WRITE", words[5], 0xBEEF);
    pins(true, false, false);
    CHECK("93CS56: busy while S is high", eeprom93cs56_q(&s_ee, s_t), 0);
    s_t += 60;
    CHECK("93CS56: then ready", eeprom93cs56_q(&s_ee, s_t), 1);
    pins(false, false, false);
    /* sequential read: the next word follows without a dummy bit */
    instr(2, 5);
    read_bits(16);
    CHECK("93CS56: sequential read's next word", read_bits(16), 0x1106);
    pins(false, false, false);
    /* PAWRITE: four words, A1-A0 counting */
    instr(3, 0x22);
    data_out(0xA0A0);
    data_out(0xA1A1);
    data_out(0xA2A2);
    data_out(0xA3A3);
    ee_end_write();
    s_t += 60;
    CHECK("93CS56: PAWRITE's third word wraps to the page's start", words[0x20], 0xA2A2);
    CHECK("93CS56: PAWRITE's first word", words[0x22], 0xA0A0);
    /* the protect register: PRREAD (all ones, flag 1: cleared) */
    s_pre = true;
    instr(2, 0);
    eeprom93cs56_q(&s_ee, s_t);
    CHECK("93CS56: PRREAD", read_bits(9), 0x1FF);
    pins(false, false, false);
    instr(0, 0xC0);                                     /* PREN */
    pins(false, false, false);
    instr(1, 0x40);                                     /* PRWRITE: 0x40 up protected */
    ee_end_write();
    s_t += 60;
    s_pre = false;
    instr(1, 0x41);
    data_out(0x1234);
    ee_end_write();
    s_t += 60;
    CHECK("93CS56: a protected word unchanged", words[0x41], 0x1141);
    instr(1, 0x3F);
    data_out(0x1234);
    ee_end_write();
    s_t += 60;
    CHECK("93CS56: below the protected area written", words[0x3F], 0x1234);
    instr(0, 0x00);                                     /* WDS */
    pins(false, false, false);
    instr(1, 0x10);
    data_out(0x5555);
    ee_end_write();
    CHECK("93CS56: no write after WDS", words[0x10], 0x1110);
}

/* ---- WD33C93A ---- */

static int s_wd_irqs;

static void wd_irq(void *ctx, bool on)
{
    (void)ctx;
    s_wd_irqs += on;
}

static uint8_t wd_reg(wd33c93_t *w, uint8_t r, uint64_t t)
{
    wd33c93_write(w, 0, r, t);
    return wd33c93_read(w, 1, t);
}

static void wd_set(wd33c93_t *w, uint8_t r, uint8_t v, uint64_t t)
{
    wd33c93_write(w, 0, r, t);
    wd33c93_write(w, 1, v, t);
}

static void test_wd(void)
{
    wd33c93_t w;
    const wd33c93_config_t cfg = { .clock_hz = 20000000, .time_hz = 1000000, .irq = wd_irq };
    wd33c93_init(&w, &cfg);
    wd33c93_reset(&w, 0);
    CHECK("WD: INT after the hardware reset", wd33c93_read(&w, 0, 0) & 0x80, 0x80);
    CHECK("WD: its status 0x00", wd_reg(&w, 0x17, 0), 0x00);
    CHECK("WD: INT cleared by the status read", wd33c93_read(&w, 0, 0) & 0x80, 0);
    /* the address register counts on (and the read of 0x17 left it at 0x18) */
    wd_set(&w, 0x03, 0x11, 1);
    wd33c93_write(&w, 1, 0x22, 1);                      /* register 4 */
    CHECK("WD: the address counts on", wd_reg(&w, 0x04, 1), 0x22);
    /* Reset with advanced features */
    wd_set(&w, 0x00, 0x08, 10);
    wd_set(&w, 0x18, 0x00, 10);
    CHECK("WD: CIP while the command runs", wd33c93_read(&w, 0, 11) & 0x10, 0x10);
    wd33c93_sync(&w, 100);
    CHECK("WD: Reset with EAF: 0x01", wd_reg(&w, 0x17, 100), 0x01);
    CHECK("WD: registers 01-16 cleared", wd_reg(&w, 0x03, 100), 0);
    /* a selection nobody answers: timeout register x 80 / 20 MHz ms */
    wd_set(&w, 0x02, 25, 200);                          /* 100 ms */
    wd_set(&w, 0x15, 3, 200);
    wd_set(&w, 0x18, 0x07, 200);
    CHECK("WD: BSY while selecting", wd33c93_read(&w, 0, 300) & 0x20, 0x20);
    CHECK("WD: when the timeout comes", wd33c93_next_event(&w), 200 + 100000);
    wd_set(&w, 0x18, 0x07, 1000);                       /* a command while BSY: ignored */
    CHECK("WD: LCI", wd33c93_read(&w, 0, 1000) & 0x40, 0x40);
    wd33c93_sync(&w, 100200);
    CHECK("WD: INT at the timeout", wd33c93_read(&w, 0, 100200) & 0x80, 0x80);
    CHECK("WD: status 0x42", wd_reg(&w, 0x17, 100200), 0x42);
    /* a command while INT is pending: LCI (Reset excepted, below); an
       initiator's command disconnected: 0x40 */
    wd_set(&w, 0x18, 0x04, 100300);
    wd33c93_sync(&w, 100400);
    wd_set(&w, 0x18, 0x07, 100400);
    CHECK("WD: a command while INT is set: LCI", wd33c93_read(&w, 0, 100400) & 0x40, 0x40);
    CHECK("WD: Disconnect while disconnected: 0x40", wd_reg(&w, 0x17, 100400), 0x40);
    /* Reset over a pending interrupt: taken, that interrupt cleared, its own
       at the end (Acorn's SCSI card's driver after the hardware reset) */
    wd33c93_reset(&w, 100410);
    wd33c93_sync(&w, 100420);
    CHECK("WD: INT after the hardware reset", wd33c93_read(&w, 0, 100420) & 0x80, 0x80);
    wd_set(&w, 0x00, 0x0F, 100430);
    wd_set(&w, 0x18, 0x00, 100430);
    CHECK("WD: Reset over INT: no LCI", wd33c93_read(&w, 0, 100431) & 0x40, 0);
    CHECK("WD: Reset over INT: INT cleared while it runs", wd33c93_read(&w, 0, 100431) & 0x80, 0);
    wd33c93_sync(&w, 100500);
    CHECK("WD: Reset over INT: its INT, 0x01 (EAF)", wd_reg(&w, 0x17, 100500), 0x01);
    /* Translate Address: 17 sectors, 4 heads, 100 cylinders; block 1000 */
    wd_set(&w, 0x03, 17, 100500);
    wd_set(&w, 0x04, 4, 100500);
    wd_set(&w, 0x05, 0, 100500);
    wd_set(&w, 0x06, 100, 100500);
    wd_set(&w, 0x07, 0, 100500);
    wd_set(&w, 0x08, 0, 100500);
    wd_set(&w, 0x09, 0x03, 100500);
    wd_set(&w, 0x0A, 0xE8, 100500);
    wd_set(&w, 0x18, 0x18, 100500);
    wd33c93_sync(&w, 100600);
    CHECK("WD: Translate Address's status", wd_reg(&w, 0x17, 100600), 0x15);
    CHECK("WD: its sector", wd_reg(&w, 0x0B, 100600), 1000 % 17);
    CHECK("WD: its head", wd_reg(&w, 0x0C, 100600), 1000 / 17 % 4);
    CHECK("WD: its cylinder", wd_reg(&w, 0x0E, 100600), 1000 / 68);
    CHECK("WD: an undefined register reads all ones", wd_reg(&w, 0x1A, 100600), 0xFF);
}

/* ---- WD33C93A as an initiator on a bus of targets ---- */

static uint8_t s_disk[64 * 512];                       /* the target's image: byte n of block b is b + n */
static scsi_target_t s_targets[8];
static uint8_t s_dma_buf[4096];                         /* the DMA channel's memory */
static uint32_t s_dma_at, s_dma_len;                    /* its position, its end (it stops there) */
static bool s_dma_on, s_dma_to_mem;

static bool disk_read(void *ctx, uint64_t off, void *buf, uint32_t n)
{
    memcpy(buf, s_disk + off, n);
    return true;
}

static bool disk_write(void *ctx, uint64_t off, const void *buf, uint32_t n)
{
    memcpy(s_disk + off, buf, n);
    return true;
}

static uint32_t test_dma(void *ctx, bool to_memory, uint8_t *buf, uint32_t n)
{
    if (!s_dma_on || to_memory != s_dma_to_mem) {
        return 0;
    }
    uint32_t k = s_dma_len - s_dma_at < n ? s_dma_len - s_dma_at : n;
    if (to_memory) {
        memcpy(s_dma_buf + s_dma_at, buf, k);
    } else {
        memcpy(buf, s_dma_buf + s_dma_at, k);
    }
    s_dma_at += k;
    if (s_dma_at == s_dma_len) {
        s_dma_on = false;
    }
    return k;
}

static void dma_arm(bool to_memory, uint32_t len)
{
    s_dma_at = 0;
    s_dma_len = len;
    s_dma_on = true;
    s_dma_to_mem = to_memory;
}

static void wd_cdb(wd33c93_t *w, const uint8_t *cdb, int n, uint64_t t)
{
    for (int i = 0; i < n; i++) {
        wd_set(w, (uint8_t)(0x03 + i), cdb[i], t);
    }
}

static void wd_tc(wd33c93_t *w, uint32_t n, uint64_t t)
{
    wd_set(w, 0x12, (uint8_t)(n >> 16), t);
    wd_set(w, 0x13, (uint8_t)(n >> 8), t);
    wd_set(w, 0x14, (uint8_t)n, t);
}

static uint32_t wd_tc_get(wd33c93_t *w, uint64_t t)
{
    return (uint32_t)wd_reg(w, 0x12, t) << 16 | (uint32_t)wd_reg(w, 0x13, t) << 8 | wd_reg(w, 0x14, t);
}

/* Runs to the interrupt (or `limit`): its status, the time in *t */
static int wd_wait(wd33c93_t *w, uint64_t *t, uint64_t limit)
{
    while (!(wd33c93_read(w, 0, *t) & 0x80)) {
        uint64_t next = wd33c93_next_event(w);
        if (next == UINT64_MAX || next > limit) {
            return -1;
        }
        *t = next;
    }
    return wd_reg(w, 0x17, *t);
}

/* A Select-With-ATN-And-Transfer to `id`: the CDB, the transfer count, the
 * expected data direction (DPD)
 */
static void wd_sat(wd33c93_t *w, int id, const uint8_t *cdb, int n, uint32_t tc, bool in, uint64_t t)
{
    wd_cdb(w, cdb, n, t);
    wd_tc(w, tc, t);
    wd_set(w, 0x10, 0x00, t);
    wd_set(w, 0x15, (uint8_t)((in ? 0x40 : 0) | id), t);
    wd_set(w, 0x0F, 0x00, t);
    wd_set(w, 0x18, 0x08, t);
}

static void test_wd_bus(void)
{
    for (size_t i = 0; i < sizeof(s_disk); i++) {
        s_disk[i] = (uint8_t)(i / 512 + i % 512);
    }
    wd33c93_config_t cfg = { .clock_hz = 20000000, .time_hz = 1000000, .irq = wd_irq, .dma = test_dma };
    for (int i = 0; i < 8; i++) {
        scsi_init(&s_targets[i]);
        cfg.bus[i] = &s_targets[i];
    }
    const scsi_drive_t drive = { .type = SCSI_DISK, .vendor = "SEAGATE", .product = "ST1480N", .revision = "9365" };
    scsi_attach(&s_targets[1], &drive);
    const scsi_io_t io = { .read = disk_read, .write = disk_write };
    scsi_medium(&s_targets[1], &io, sizeof(s_disk), false);
    s_targets[1].unit_attention = false;                /* (its power-on attention: checked below by hand) */

    wd33c93_t w;
    wd33c93_init(&w, &cfg);
    uint64_t t = 0;
    wd33c93_reset(&w, t);
    wd_reg(&w, 0x17, t);
    wd_set(&w, 0x00, 0x88, t);                          /* the PROM's own ID: EAF, 16-20 MHz, ID 0 */
    wd_set(&w, 0x18, 0x00, t);
    CHECK("WD bus: Reset", wd_wait(&w, &t, 1000), 0x01);
    wd_set(&w, 0x16, 0x80, t);                          /* ER: the Identify allows disconnection */
    wd_set(&w, 0x01, 0x2D, t);                          /* burst DMA, EDI, IDI, HSP */
    wd_set(&w, 0x02, 8, t);                             /* 32 ms */

    /* nobody at ID 3: the timeout, the command phase register still 0 */
    static const uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
    dma_arm(true, 36);
    wd_sat(&w, 3, inquiry, 6, 36, true, t);
    uint64_t t0 = t;
    CHECK("WD bus: SAT to nobody: 0x42", wd_wait(&w, &t, t0 + 100000), 0x42);
    CHECK("WD bus: ... after 32 ms", t - t0, 32000);
    CHECK("WD bus: ... no selection: phase 0", wd_reg(&w, 0x10, t), 0x00);

    /* INQUIRY at ID 1 through the DMA channel */
    memset(s_dma_buf, 0, sizeof(s_dma_buf));
    dma_arm(true, 36);
    wd_sat(&w, 1, inquiry, 6, 36, true, t);
    CHECK("WD bus: BSY during SAT", wd33c93_read(&w, 0, t) & 0x20, 0x20);
    t0 = t;
    CHECK("WD bus: INQUIRY: 0x16", wd_wait(&w, &t, t0 + 1000), 0x16);
    CHECK("WD bus: ... phase 0x60", wd_reg(&w, 0x10, t), 0x60);
    CHECK("WD bus: ... the status byte GOOD in the LUN register", wd_reg(&w, 0x0F, t), 0x00);
    CHECK("WD bus: ... transfer count 0", wd_tc_get(&w, t), 0);
    CHECK("WD bus: ... the vendor in memory", memcmp(s_dma_buf + 8, "SEAGATE ST1480N", 15), 0);
    CHECK("WD bus: ... not BSY after", wd33c93_read(&w, 0, t) & 0x20, 0);
    CHECK("WD bus: ... some time on the bus", t - t0 > 4 && t - t0 < 100, 1);

    /* READ(10) of two blocks, the DMA channel stopped after 700 bytes until it's given more */
    static const uint8_t read2[10] = { 0x28, 0, 0, 0, 0, 5, 0, 0, 2, 0 };
    memset(s_dma_buf, 0, sizeof(s_dma_buf));
    dma_arm(true, 700);
    wd_sat(&w, 1, read2, 10, 1024, true, t);
    CHECK("WD bus: DMA stopped: no interrupt", wd_wait(&w, &t, t + 10000), -1);
    CHECK("WD bus: ... waiting for the channel", wd33c93_dma_waiting(&w), 1);
    CHECK("WD bus: ... still BSY", wd33c93_read(&w, 0, t) & 0x20, 0x20);
    s_dma_len = 1024;
    s_dma_on = true;
    wd33c93_dma_ready(&w, t);
    CHECK("WD bus: ... resumed: 0x16", wd_wait(&w, &t, t + 10000), 0x16);
    CHECK("WD bus: ... block 5's byte 0", s_dma_buf[0], 5);
    CHECK("WD bus: ... block 5's byte 511", s_dma_buf[511], (5 + 511) & 0xFF);
    CHECK("WD bus: ... block 6's byte 187, past the stop", s_dma_buf[699], 6 + 187);
    CHECK("WD bus: ... block 6's byte 100", s_dma_buf[512 + 100], 6 + 100);

    /* REQUEST SENSE: 18 bytes where 32 were counted: terminated in the status phase, resumed at 0x46 */
    static const uint8_t sense[6] = { 0x03, 0, 0, 0, 18, 0 };
    dma_arm(true, 32);
    wd_sat(&w, 1, sense, 6, 32, true, t);
    CHECK("WD bus: short data: 0x4B", wd_wait(&w, &t, t + 10000), 0x4B);
    CHECK("WD bus: ... the residual", wd_tc_get(&w, t), 14);
    CHECK("WD bus: ... phase after the command (0x36)", wd_reg(&w, 0x10, t), 0x36);
    CHECK("WD bus: ... the sense's response code", s_dma_buf[0], 0x70);
    wd_set(&w, 0x10, 0x46, t);
    wd_set(&w, 0x18, 0x08, t);
    CHECK("WD bus: ... resumed at 0x46: 0x16", wd_wait(&w, &t, t + 10000), 0x16);

    /* TEST UNIT READY with a unit attention: CHECK CONDITION in the LUN register */
    static const uint8_t tur[6] = { 0 };
    s_targets[1].unit_attention = true;
    wd_sat(&w, 1, tur, 6, 0, false, t);
    CHECK("WD bus: TUR: 0x16", wd_wait(&w, &t, t + 10000), 0x16);
    CHECK("WD bus: ... CHECK CONDITION", wd_reg(&w, 0x0F, t), 0x02);

    /* the data phase's direction checked in advanced mode: a read expected out */
    dma_arm(true, 36);
    wd_sat(&w, 1, inquiry, 6, 36, false, t);
    CHECK("WD bus: DPD mismatch: 0x49", wd_wait(&w, &t, t + 10000), 0x49);
    wd_set(&w, 0x18, 0x04, t);                          /* Disconnect: no interrupt */
    CHECK("WD bus: ... Disconnect: no interrupt", wd_wait(&w, &t, t + 1000), -1);
    t += 10;                                            /* (past its CIP) */

    /* WRITE(10) of one block from memory */
    static const uint8_t write1[10] = { 0x2A, 0, 0, 0, 0, 9, 0, 0, 1, 0 };
    for (int i = 0; i < 512; i++) {
        s_dma_buf[i] = (uint8_t)(0xA5 ^ i);
    }
    dma_arm(false, 512);
    wd_sat(&w, 1, write1, 10, 512, false, t);
    CHECK("WD bus: WRITE: 0x16", wd_wait(&w, &t, t + 10000), 0x16);
    CHECK("WD bus: ... block 9's bytes", s_disk[9 * 512 + 3] == (0xA5 ^ 3) && s_disk[9 * 512 + 511] == ((0xA5 ^ 511) & 0xFF), 1);

    /* polled I/O (no DMA): INQUIRY's bytes through the data register */
    wd_set(&w, 0x01, 0x08, t);                          /* polled, EDI */
    wd_sat(&w, 1, inquiry, 6, 36, true, t);
    uint8_t got[36];
    int n = 0;
    for (int guard = 0; guard < 1000 && n < 36; guard++) {
        uint8_t asr = wd33c93_read(&w, 0, t);
        if (asr & 0x01) {
            wd33c93_write(&w, 0, 0x19, t);
            got[n++] = wd33c93_read(&w, 1, t);
        }
        t += 1;
        wd33c93_sync(&w, t);
    }
    CHECK("WD bus: polled: 36 bytes read", n, 36);
    CHECK("WD bus: ... the product", memcmp(got + 16, "ST1480N", 7), 0);
    CHECK("WD bus: ... then 0x16", wd_wait(&w, &t, t + 10000), 0x16);

    /* Select-With-ATN, then Transfer Info in each phase through the data register */
    wd_set(&w, 0x15, 1, t);
    wd_set(&w, 0x18, 0x06, t);
    CHECK("WD bus: Select-With-ATN: 0x11", wd_wait(&w, &t, t + 1000), 0x11);
    CHECK("WD bus: ... the first REQ: Message Out (0x8E)", wd_wait(&w, &t, t + 1000), 0x8E);
    wd_set(&w, 0x18, 0xA0, t);                          /* Transfer Info, SBT */
    CHECK("WD bus: ... DBR for the Identify", wd33c93_read(&w, 0, t) & 0x01, 0x01);
    wd_set(&w, 0x19, 0x80, t);
    CHECK("WD bus: ... then the command phase (0x1A)", wd_wait(&w, &t, t + 1000), 0x1A);
    wd_tc(&w, 6, t);
    wd_set(&w, 0x18, 0x20, t);
    for (int i = 0; i < 6; i++) {
        wd_set(&w, 0x19, tur[i], t);
    }
    CHECK("WD bus: ... the CDB, then the status phase (0x1B)", wd_wait(&w, &t, t + 1000), 0x1B);
    wd_set(&w, 0x18, 0xA0, t);
    CHECK("WD bus: ... the status, then Message In (0x1F)", wd_wait(&w, &t, t + 1000), 0x1F);
    CHECK("WD bus: ... the status byte GOOD", wd_reg(&w, 0x19, t), 0x00);
    wd_set(&w, 0x18, 0xA0, t);
    CHECK("WD bus: ... Message In paused, ACK held (0x20)", wd_wait(&w, &t, t + 1000), 0x20);
    CHECK("WD bus: ... Command Complete", wd_reg(&w, 0x19, t), 0x00);
    CHECK("WD bus: ... nothing until Negate ACK", wd_wait(&w, &t, t + 1000), -1);
    wd_set(&w, 0x18, 0x03, t);
    CHECK("WD bus: ... then the bus free (0x85)", wd_wait(&w, &t, t + 1000), 0x85);
    CHECK("WD bus: ... disconnected: Transfer Info refused (0x40)",
          (wd_set(&w, 0x18, 0x20, t), wd_wait(&w, &t, t + 1000)), 0x40);

    /* the PROM's synchronous negotiation: Identify and SDTR in one Transfer
       Info with ATN held (the target stays in Message Out), MESSAGE REJECT */
    t += 10;
    wd_set(&w, 0x15, 1, t);
    wd_set(&w, 0x18, 0x06, t);
    CHECK("WD bus: SDTR: 0x11", wd_wait(&w, &t, t + 1000), 0x11);
    CHECK("WD bus: ... 0x8E", wd_wait(&w, &t, t + 1000), 0x8E);
    wd_tc(&w, 6, t);
    wd_set(&w, 0x18, 0x20, t);
    static const uint8_t sdtr[6] = { 0x80, 0x01, 0x03, 0x01, 50, 8 };
    for (int i = 0; i < 6; i++) {
        wd_set(&w, 0x19, sdtr[i], t);
    }
    CHECK("WD bus: ... all six bytes, then Message In (0x1F)", wd_wait(&w, &t, t + 1000), 0x1F);
    wd_set(&w, 0x18, 0xA0, t);
    CHECK("WD bus: ... paused (0x20)", wd_wait(&w, &t, t + 1000), 0x20);
    CHECK("WD bus: ... MESSAGE REJECT", wd_reg(&w, 0x19, t), 0x07);
    wd_set(&w, 0x18, 0x03, t);
    CHECK("WD bus: ... then the command phase's REQ (0x8A)", wd_wait(&w, &t, t + 1000), 0x8A);
}

/* ---- The Z85130 ESCC (escc.h), time in microseconds ---- */

static escc_t s_escc;
static uint8_t s_sent[2][32];
static int s_nsent[2];
static uint64_t s_sent_at[2][32];
static uint64_t s_escc_now;
static bool s_escc_irq;

static void escc_tx(void *ctx, int ch, uint8_t b)
{
    (void)ctx;
    if (s_nsent[ch] < 32) {
        s_sent_at[ch][s_nsent[ch]] = s_escc_now;
        s_sent[ch][s_nsent[ch]++] = b;
    }
}

static void escc_irq(void *ctx, bool on)
{
    (void)ctx;
    s_escc_irq = on;
}

static void wreg(int ch, int reg, uint8_t v, uint64_t t)
{
    escc_write(&s_escc, ch, false, (uint8_t)(reg & 7) | (reg & 8 ? 0x08 : 0), t);
    escc_write(&s_escc, ch, false, v, t);
}

static uint8_t rreg(int ch, int reg, uint64_t t)
{
    if (reg) {
        escc_write(&s_escc, ch, false, (uint8_t)(reg & 7) | (reg & 8 ? 0x08 : 0), t);
    }
    return escc_read(&s_escc, ch, false, t);
}

static void sync_to(uint64_t t)
{
    while (escc_next_event(&s_escc) <= t) {
        s_escc_now = escc_next_event(&s_escc);
        escc_sync(&s_escc, s_escc_now);
    }
    s_escc_now = t;
    escc_sync(&s_escc, t);
}

/* 9600 baud, 8N1 from the baud rate generator on RTxC's 3.6864 MHz: a
 * character is 10 bits, 1041.67 us
 */
static void async_9600(int ch)
{
    wreg(ch, 4, 0x44, 0);
    wreg(ch, 3, 0xC1, 0);
    wreg(ch, 5, 0x68, 0);
    wreg(ch, 11, 0x50, 0);
    wreg(ch, 12, 10, 0);
    wreg(ch, 13, 0, 0);
    wreg(ch, 14, 0x01, 0);
}

#define CHAR_US 1042

static void test_escc(void)
{
    const z8530_config_t cfg = { .pclk = 10000000, .rtxc = 3686400, .time_hz = 1000000, .tx = escc_tx, .irq = escc_irq };
    escc_init(&s_escc, &cfg);
    /* WR7' and the extended reads (the PROM's test: WR15 1, WR7 0x40, RR14) */
    CHECK("ESCC: RR14 without the extended read (the Z8530's RR10 image)", rreg(Z8530_A, 14, 0), 0);
    CHECK("ESCC: WR7' after a reset", s_escc.wr7p[Z8530_A], 0x20);
    wreg(Z8530_A, 7, 0x7E, 0);                          /* (WR15 bit 0 clear: the SDLC flag, not WR7') */
    CHECK("ESCC: WR7 without WR15 bit 0 leaves WR7'", s_escc.wr7p[Z8530_A], 0x20);
    wreg(Z8530_A, 15, 0x01, 0);
    wreg(Z8530_A, 7, 0x40, 0);
    CHECK("ESCC: RR14 reads WR7' (extended read)", rreg(Z8530_A, 14, 0), 0x40);
    wreg(Z8530_A, 4, 0x45, 0);
    wreg(Z8530_A, 3, 0xC0, 0);
    wreg(Z8530_A, 10, 0x80, 0);
    CHECK("ESCC: RR4 reads WR4", rreg(Z8530_A, 4, 0), 0x45);
    CHECK("ESCC: RR9 reads WR3", rreg(Z8530_A, 9, 0), 0xC0);
    CHECK("ESCC: RR11 reads WR10", rreg(Z8530_A, 11, 0), 0x80);
    CHECK("ESCC: channel B's WR7' apart", s_escc.wr7p[Z8530_B], 0x20);
    wreg(Z8530_A, 9, 0xC0, 0);                          /* hardware reset */
    CHECK("ESCC: WR7' back to 0x20 by a reset", s_escc.wr7p[Z8530_A], 0x20);

    /* the transmit FIFO: the shift register and four entries; a fifth write is lost */
    async_9600(Z8530_A);
    s_nsent[0] = 0;
    for (int i = 0; i < 6; i++) {
        if (i == 4) {
            CHECK("ESCC: TBE with one entry free", rreg(Z8530_A, 0, 0) & 0x04, 0x04);
        }
        escc_write(&s_escc, Z8530_A, true, (uint8_t)('a' + i), 0);
    }
    CHECK("ESCC: TBE clear with the FIFO full", rreg(Z8530_A, 0, 0) & 0x04, 0);
    CHECK("ESCC: All Sent clear while the FIFO holds any", rreg(Z8530_A, 1, 0) & 0x01, 0);
    sync_to(10 * CHAR_US);
    CHECK("ESCC: five characters sent (the sixth lost)", s_nsent[0], 5);
    CHECK("ESCC: in order", s_sent[0][0] == 'a' && s_sent[0][4] == 'e', 1);
    CHECK("ESCC: the first a character's time after its write", s_sent_at[0][0], 1042);
    CHECK("ESCC: the fifth five later", s_sent_at[0][4] >= 5200 && s_sent_at[0][4] <= 5210, 1);
    CHECK("ESCC: All Sent at the end", rreg(Z8530_A, 1, 0) & 0x01, 1);

    /* the transmit interrupt: WR7' bit 5 (set by the reset) when the FIFO is
       empty, i.e. as the last character starts; clear, as each entry frees */
    wreg(Z8530_A, 1, 0x02, 20000);
    wreg(Z8530_A, 9, 0x08, 20000);
    s_escc_now = 20000;
    for (int i = 0; i < 4; i++) {
        escc_write(&s_escc, Z8530_A, true, (uint8_t)('0' + i), 20000);
    }
    sync_to(20000 + 2 * CHAR_US + 500);
    CHECK("ESCC: no TBE interrupt while the FIFO holds any (bit 5)", s_escc_irq, 0);
    sync_to(20000 + 3 * CHAR_US + 10);
    CHECK("ESCC: the TBE interrupt once the FIFO is empty (bit 5)", s_escc_irq, 1);
    sync_to(40000);
    wreg(Z8530_A, 0, 0x28, 40000);                      /* reset Tx IP */
    CHECK("ESCC: the interrupt answered", s_escc_irq, 0);
    wreg(Z8530_A, 15, 0x01, 40000);
    wreg(Z8530_A, 7, 0x00, 40000);                      /* WR7' bit 5 clear */
    wreg(Z8530_A, 15, 0x00, 40000);
    for (int i = 0; i < 4; i++) {
        escc_write(&s_escc, Z8530_A, true, (uint8_t)('0' + i), 40000);
    }
    CHECK("ESCC: no interrupt right after the writes", s_escc_irq, 0);
    sync_to(40000 + CHAR_US + 10);
    CHECK("ESCC: the TBE interrupt as an entry frees (bit 5 clear)", s_escc_irq, 1);

    /* local loopback: the character back in its own receiver, not on the line;
       RxD ignored */
    escc_reset(&s_escc, 60000);
    async_9600(Z8530_B);
    wreg(Z8530_B, 14, 0x11, 60000);
    s_nsent[1] = 0;
    s_escc_now = 60000;
    escc_write(&s_escc, Z8530_B, true, 0x55, 60000);
    CHECK("ESCC loopback: the line's character ignored (accepted)", escc_receive(&s_escc, Z8530_B, 0x99, 60000), 1);
    sync_to(60000 + 3 * CHAR_US);
    CHECK("ESCC loopback: nothing on the line", s_nsent[1], 0);
    CHECK("ESCC loopback: received", rreg(Z8530_B, 0, s_escc_now) & 0x01, 1);
    CHECK("ESCC loopback: the character sent", escc_read(&s_escc, Z8530_B, true, s_escc_now), 0x55);
    CHECK("ESCC loopback: only it", rreg(Z8530_B, 0, s_escc_now) & 0x01, 0);
    wreg(Z8530_B, 14, 0x01, s_escc_now);
    escc_write(&s_escc, Z8530_B, true, 0x66, s_escc_now);
    sync_to(s_escc_now + 2 * CHAR_US);
    CHECK("ESCC: out of loopback, on the line", s_nsent[1] == 1 && s_sent[1][0] == 0x66, 1);
}

/* ---- The keyboard and the mouse (sgikbd.h), keyboard(7) and mouse(7) ---- */

static int kbd_bytes(sgikbd_t *k, uint8_t *out, int max)
{
    int n = 0;
    uint8_t b;
    while (n < max && sgikbd_pop(k, &b)) {
        out[n++] = b;
    }
    return n;
}

/* The beeper (sgikbd_sound()): a beep's tone for its 0.2 s, clicks */
static void test_kbd_sound(void)
{
    sgikbd_t k;
    sgikbd_init(&k, 0);
    sgikbd_voice_t v = { 0 };
    static int16_t buf[4000];
    memset(buf, 0, sizeof(buf));
    sgikbd_sound(&k, &v, buf, 4000, 8000, 1000000);
    int loud = 0;
    for (int i = 0; i < 4000; i++) {
        loud += buf[i] != 0;
    }
    CHECK("beeper: silent at power-up", loud, 0);
    sgikbd_control(&k, 0x02 | 0x08, 1000000);          /* a short beep, clicks off */
    sgikbd_sound(&k, &v, buf, 4000, 8000, 1000000);     /* (0.5 s from the beep's start) */
    int crossings = 0, last = -1;
    loud = 0;
    for (int i = 0; i < 4000; i++) {
        loud += buf[i] != 0;
        if (buf[i]) {
            last = i;
        }
        crossings += i && (buf[i] < 0) != (buf[i - 1] < 0) && buf[i] && buf[i - 1];
    }
    CHECK("beeper: a short beep lasts 0.2 s (1600 samples)", loud, 1600);
    CHECK("beeper: ... and ends there", last, 1599);
    CHECK("beeper: ~2 kHz (crossings in 0.2 s)", crossings >= 790 && crossings <= 810, 1);
    sgikbd_control(&k, 0x00, 1600000);                 /* clicks on (bit 3 clear) */
    sgikbd_key(&k, 50, true, 1600000);
    sgikbd_key(&k, 50, false, 1600000);
    memset(buf, 0, sizeof(buf));
    sgikbd_sound(&k, &v, buf, 4000, 8000, 1600000);
    loud = 0;
    for (int i = 0; i < 4000; i++) {
        loud += buf[i] != 0;
    }
    CHECK("beeper: a click: 2 ms (16 samples)", loud, 16);
    sgikbd_control(&k, 0x08, 1700000);                 /* clicks off: a key makes none */
    sgikbd_key(&k, 50, true, 1700000);
    memset(buf, 0, sizeof(buf));
    sgikbd_sound(&k, &v, buf, 4000, 8000, 1700000);
    loud = 0;
    for (int i = 0; i < 4000; i++) {
        loud += buf[i] != 0;
    }
    CHECK("beeper: clicks off: no click", loud + (int)k.clicks, 1);
}

static void test_kbd(void)
{
    sgikbd_t k;
    uint8_t b[16];
    sgikbd_init(&k, 0x05);
    CHECK("keyboard: silent at power-up", kbd_bytes(&k, b, 16), 0);
    sgikbd_control(&k, 0x10, 0);
    CHECK("keyboard: the configuration answer's length", kbd_bytes(&k, b, 16), 2);
    CHECK("keyboard: 110 first", b[0], 110);
    CHECK("keyboard: then the DIP switch", b[1], 0x05);
    sgikbd_control(&k, 0x60, 0);
    CHECK("keyboard: control A's lights (NUM, CAPS)", k.lights, 0x03);
    sgikbd_control(&k, 0x05, 0);
    CHECK("keyboard: control B's SCROLL LOCK", k.lights, 0x07);
    sgikbd_control(&k, 0x43, 0);
    CHECK("keyboard: control B complements ds1 and ds2, sets L3 (ds6)", k.lights, 0x40);
    sgikbd_control(&k, 0x08, 0);
    CHECK("keyboard: click disabled", k.click, 0);
    CHECK("keyboard: control A turned NUM and CAPS off", k.lights & 0x03, 0);
    sgikbd_control(&k, 0x02, 0);
    sgikbd_control(&k, 0x04, 0);
    CHECK("keyboard: a short and a long beep", k.beeps, 2);
    CHECK("keyboard: the long one's end", k.beep_until, 1000000);
    /* keys: the code down, the code | 0x80 up, nothing twice */
    sgikbd_key(&k, 10, true, 0);
    sgikbd_key(&k, 10, true, 0);
    sgikbd_key(&k, 10, false, 0);
    CHECK("keyboard: down and up", kbd_bytes(&k, b, 16), 2);
    CHECK("keyboard: A down (10)", b[0], 10);
    CHECK("keyboard: A up (10 | 0x80)", b[1], 0x8A);
    /* auto-repeat: after 0.65 s, 28 a second, the last key; not for "!!" keys */
    sgikbd_control(&k, 0x80, 0);
    sgikbd_key(&k, 10, true, 0);
    kbd_bytes(&k, b, 16);
    sgikbd_sync(&k, 649999);
    CHECK("keyboard: no repeat before 0.65 s", kbd_bytes(&k, b, 16), 0);
    sgikbd_sync(&k, 650000);
    CHECK("keyboard: the first repeat at 0.65 s", kbd_bytes(&k, b, 16), 1);
    CHECK("keyboard: it's the key's down code", b[0], 10);
    sgikbd_sync(&k, 650000 + 35714 * 2);
    CHECK("keyboard: then 28 a second", kbd_bytes(&k, b, 16), 2);
    sgikbd_key(&k, 10, false, 800000);
    sgikbd_sync(&k, 2000000);
    CHECK("keyboard: released: no more repeats", kbd_bytes(&k, b, 16), 1);
    sgikbd_key(&k, 5, true, 2000000);                   /* left shift: "!!" */
    sgikbd_sync(&k, 4000000);
    CHECK("keyboard: shift doesn't repeat", kbd_bytes(&k, b, 16), 1);
    sgikbd_control(&k, 0x00, 4000000);
    sgikbd_key(&k, 11, true, 4000000);
    sgikbd_sync(&k, 6000000);
    CHECK("keyboard: auto-repeat off", kbd_bytes(&k, b, 16), 1);
    /* HID usages at their places */
    CHECK("HID a", sgikbd_from_hid(0x04), 10);
    CHECK("HID 1", sgikbd_from_hid(0x1E), 7);
    CHECK("HID Return", sgikbd_from_hid(0x28), 50);
    CHECK("HID Backspace", sgikbd_from_hid(0x2A), 60);
    CHECK("HID Delete", sgikbd_from_hid(0x4C), 61);
    CHECK("HID F12", sgikbd_from_hid(0x45), 97);
    CHECK("HID pad 5", sgikbd_from_hid(0x5D), 68);
    CHECK("HID left shift", sgikbd_from_hid(0xE1), 5);
    CHECK("HID right Alt", sgikbd_from_hid(0xE6), 84);
    CHECK("HID left GUI: no key", sgikbd_from_hid(0xE3), -1);
    CHECK("HID 0x03: no key", sgikbd_from_hid(0x03), -1);
    bool sh;
    CHECK("ASCII a", sgikbd_from_ascii('a', &sh) == 10 && !sh, 1);
    CHECK("ASCII A: shifted", sgikbd_from_ascii('A', &sh) == 10 && sh, 1);
    CHECK("ASCII #: shifted 3", sgikbd_from_ascii('#', &sh) == 14 && sh, 1);
    CHECK("ASCII ~: shifted `", sgikbd_from_ascii('~', &sh) == 54 && sh, 1);
    CHECK("ASCII Return", sgikbd_from_ascii('\r', &sh), 50);

    /* the mouse: 10000LMR (0 pressed), X1 Y1 X2 Y2, right and up positive */
    sgims_t m;
    sgims_init(&m);
    CHECK("mouse: nothing to send at first", sgims_block(&m, b), 0);
    sgims_move(&m, 3, 2, 1);
    CHECK("mouse: a block", sgims_block(&m, b), 1);
    CHECK("mouse: sync, left pressed", b[0], 0x83);
    CHECK("mouse: X1", (int8_t)b[1], 3);
    CHECK("mouse: Y1 up positive", (int8_t)b[2], -2);
    CHECK("mouse: X2, Y2", b[3] | b[4], 0);
    CHECK("mouse: then nothing", sgims_block(&m, b), 0);
    sgims_move(&m, 200, 0, 1);
    sgims_block(&m, b);
    CHECK("mouse: X1 + X2 carry 200", (int8_t)b[1] + (int8_t)b[3], 200);
    sgims_move(&m, -300, 0, 2);
    sgims_block(&m, b);
    CHECK("mouse: right pressed", b[0], 0x86);
    CHECK("mouse: -240 in one block", (int8_t)b[1] + (int8_t)b[3], -240);
    CHECK("mouse: no move byte looks like a block's first (0x80-0x87)",
          (b[1] & 0xF8) == 0x80 || (b[2] & 0xF8) == 0x80 || (b[3] & 0xF8) == 0x80 || (b[4] & 0xF8) == 0x80, 0);
    CHECK("mouse: the rest in the next", sgims_block(&m, b) && (int8_t)b[1] == -60, 1);
    sgims_move(&m, 0, 300, 2);                          /* (down: the mouse's y negative) */
    sgims_block(&m, b);
    CHECK("mouse: 300 down, no byte 0x80-0x87", (b[2] & 0xF8) == 0x80 || (b[4] & 0xF8) == 0x80, 0);
    CHECK("mouse: 300 down, the rest next", sgims_block(&m, b) && (int8_t)b[2] == -60, 1);
    sgims_move(&m, 0, 0, 4);
    sgims_block(&m, b);
    CHECK("mouse: middle pressed", b[0], 0x85);
    sgims_move(&m, 0, 0, 4);
    CHECK("mouse: no change, no block", sgims_block(&m, b), 0);
}

/* ---- LG1 (lg1.h) ---- */

static lg1_t s_g;

static void rex_w(uint32_t off, uint32_t v)
{
    lg1_write(&s_g, off, 4, v);
}

static uint32_t rex_r(uint32_t off)
{
    return lg1_read(&s_g, off, 4);
}

/* A byte through the latch to the DAC (0x47E8) or the VC1 (0x47F0) */
static void latch_w(uint32_t reg, int sel, uint8_t v)
{
    rex_w(0x47EC, (uint32_t)sel);
    rex_w(reg, v);
    rex_w(reg | 0x800, v);
}

static uint8_t latch_r(uint32_t reg, int sel)
{
    rex_w(0x47EC, (uint32_t)sel);
    rex_r(reg | 0x800);
    return (uint8_t)rex_r(reg);
}

static uint8_t px(int x, int y)
{
    return s_g.vram[y * LG1_WIDTH + x];
}

static void rect(int x0, int y0, int x1, int y1, uint8_t colour, uint32_t cmd)
{
    rex_w(0x0C, (uint32_t)x0);
    rex_w(0x1C, (uint32_t)y0);
    rex_w(0x84, (uint32_t)x1);
    rex_w(0x88, (uint32_t)y1);
    rex_w(0x38, colour);
    rex_w(0x00, cmd);
    rex_r(0x800);                                       /* GO: the command register read */
}

/* 12.11 fixed point as GL writes XSTARTF, YSTARTF, XENDF, YENDF and the
 * colours (a float plus 4096.0: the low 23 bits) */
static uint32_t f11(double v)
{
    return (uint32_t)(v * 2048.0 + 0.5) & 0x7FFFFF;
}

/* A slope as GL writes it: sign and magnitude, the magnitude in bits 22:0
 * with 15 fraction bits (MINORSLOPE) or 11 (the colours') */
static uint32_t slope(double v, int frac)
{
    return (v < 0 ? 0x80000000u : 0) | ((uint32_t)((v < 0 ? -v : v) * (1 << frac) + 0.5) & 0x7FFFFF);
}

static uint16_t *line_buf(void)
{
    static uint16_t b[LG1_WIDTH];
    return b;
}

static void span_at(int x0, int x1, int y, uint32_t cmd)
{
    rex_w(0x0C, (uint32_t)x0);
    rex_w(0x1C, (uint32_t)y);
    rex_w(0x84, (uint32_t)x1);
    rex_w(0x00, cmd);
    rex_r(0x800);
}

/* What IRIX's GL and X server draw (lg1.c: lines, the stipple, shading, RGB
 * mode, XYWIN, the screen masks and clip IDs, double buffers, their display) */
static void test_lg1_gl(void)
{
    memset(s_g.vram, 0, LG1_WIDTH * LG1_VRAM_ROWS);
    rex_w(0x47A8, 0x20000000);
    rex_w(0x08, 0x00FF0000);
    rex_w(0x38, 7);
    /* the latch: a GO write alone carries its byte (lightSetDisplayMode()) */
    rex_w(0x47EC, 5);
    rex_w(0x4FF0, 0x00);
    rex_w(0x47EC, 4);
    rex_w(0x4FF0, 0x02);
    rex_w(0x47EC, 1);
    rex_w(0x4FF0, 0x03);
    rex_w(0x4FF0, 0x3F);
    CHECK("VC1: GO writes alone carry their bytes (DID 1's mode 0x033F)",
          s_g.vc1_xmap[2] == 0x03 && s_g.vc1_xmap[3] == 0x3F, 1);
    latch_w(0x47F0, 5, 0x00);
    latch_w(0x47F0, 4, 0x80);
    CHECK("VC1: address 0x80 reads the mode table's last byte (lightPositionCursor())", latch_r(0x47F0, 0), 0x3F);
    /* an x-major line from (100, 200) to x 110, dy/dx 0.5, started by
       MINORSLOPE's GO write (GL's __line()) */
    rex_w(0x00, 0x30000141);
    rex_w(0x10, f11(100));
    rex_w(0x20, f11(200));
    rex_w(0x18, f11(110));
    rex_w(0x830, slope(0.5, 15));
    CHECK("REX x-major line: its start", px(100, 200), 7);
    CHECK("REX x-major line: y by MINORSLOPE (x 102: y 201, x 105: y 202)", px(102, 201) == 7 && px(105, 202) == 7 &&
          px(102, 200) == 0 && px(105, 203) == 0, 1);
    CHECK("REX x-major line: its end drawn, not past", px(110, 205) == 7 && px(111, 205) == 0 && px(99, 200) == 0, 1);
    /* a y-major line upwards, slope -0.25 (sign and magnitude), then its
       wide line's pass by a GO write of XSTARTF alone: from the same YSTART */
    rex_w(0x00, 0x30000201);
    rex_w(0x20, f11(100));
    rex_w(0x10, f11(300));
    rex_w(0x28, f11(90));
    rex_w(0x830, slope(-0.25, 15));
    CHECK("REX y-major line: x by MINORSLOPE's sign and magnitude", px(300, 100) == 7 && px(299, 99) == 7 &&
          px(299, 96) == 7 && px(298, 95) == 7 && px(297, 90) == 7, 1);
    CHECK("REX y-major line: not past YEND", px(297, 89) == 0 && px(300, 101) == 0, 1);
    rex_w(0x810, f11(301));
    CHECK("REX wide line: a pass from YSTART as written, not where the last line left it",
          px(301, 100) == 7 && px(298, 90) == 7, 1);
    /* the stipple: 0xFF00FF00, 32 bits, a pixel a bit */
    rex_w(0x64, 0xFF00FF00);
    rex_w(0x68, 0x000F0101);
    rex_w(0x00, 0x30000941);
    rex_w(0x10, f11(100));
    rex_w(0x20, f11(300));
    rex_w(0x18, f11(111));
    rex_w(0x830, slope(0, 15));
    CHECK("REX stipple: bits set drawn, clear ones not", px(100, 300) == 7 && px(107, 300) == 7 && px(108, 300) == 0 &&
          px(111, 300) == 0, 1);
    rex_w(0x00, 0x30002941);                            /* LSCONTINUE: from bit 12 (clear) */
    rex_w(0x20, f11(301));
    rex_w(0x10, f11(100));
    rex_w(0x18, f11(103));
    rex_w(0x830, slope(0, 15));
    CHECK("REX stipple: LSCONTINUE goes on from where it stopped", px(100, 301), 0);
    rex_w(0x00, 0x30002941);
    rex_w(0x20, f11(302));
    rex_w(0x10, f11(100));
    rex_w(0x18, f11(107));
    rex_w(0x830, slope(0, 15));                         /* (bits 16-23: set) */
    CHECK("REX stipple: LSCONTINUE on into the next set bits", px(100, 302) == 7 && px(107, 302) == 7, 1);
    rex_w(0x800, 0x00002002);                           /* LSPATSAVE (at bit 24) */
    rex_w(0x00, 0x30000941);
    rex_w(0x20, f11(303));
    rex_w(0x10, f11(100));
    rex_w(0x18, f11(103));
    rex_w(0x830, slope(0, 15));
    CHECK("REX stipple: LSPATSAVE, then a line without LSCONTINUE from there (bit 24: clear)", px(100, 303), 0);
    /* shading: COLORREDF 10, SLOPERED 1.0 a pixel (GL's polygon spans);
       then -1.0 */
    rex_w(0x3C, f11(10));
    rex_w(0x50, slope(1.0, 11));
    span_at(500, 505, 310, 0x30020121);
    CHECK("REX shading: the colour steps by SLOPERED", px(500, 310) == 10 && px(503, 310) == 13 && px(505, 310) == 15 &&
          px(506, 310) == 0, 1);
    rex_w(0x3C, f11(10));
    rex_w(0x50, slope(-1.0, 11));
    span_at(500, 505, 311, 0x30020121);
    CHECK("REX shading: a negative slope (sign and magnitude)", px(505, 311), 5);
    /* RGB mode: red 255, green 0, blue 255 as 3-3-2 (red 7:5, blue 4:3) */
    rex_w(0x3C, f11(255));
    rex_w(0x44, f11(0));
    rex_w(0x4C, f11(255));
    span_at(510, 510, 312, 0x30004121);
    CHECK("REX RGB mode: the index from red, green and blue", px(510, 312), 0xF8);
    rex_w(0x38, 7);
    /* GL's polygon spans (LRQPOLY): a right edge left of the start is empty */
    span_at(520, 515, 313, 0x32000121);
    CHECK("REX polygon span: right edge left of XSTART: nothing", px(515, 313) == 0 && px(520, 313) == 0, 1);
    span_at(520, 525, 313, 0x32000121);
    CHECK("REX polygon span: drawn to XEND", px(520, 313) == 7 && px(525, 313) == 7 && px(526, 313) == 0, 1);
    /* XSTATE's top bits as command bits: COLORAUX (the X server's 0x13FF0000) */
    rex_w(0x08, 0x13FF0000);
    rex_w(0x0C, 530);
    rex_w(0x1C, 350);
    rex_w(0x84, 533);
    rex_w(0x00, 0x00000121);
    rex_w(0x870, 0x0A0B0C0D);
    rex_w(0x08, 0x00FF0000);
    CHECK("REX XSTATE's COLORAUX: the host's pixels", px(530, 350) == 0x0A && px(533, 350) == 0x0D, 1);
    rex_w(0x38, 7);
    /* the X server's clipped spans: SMASK1 with its 2048, AUX2 0x20000F11 */
    rex_w(0x7C, (uint32_t)(2048 + 610) << 16 | (2048 + 600));
    rex_w(0x80, (uint32_t)(2048 + 320) << 16 | (2048 + 320));
    rex_w(0x47A8, 0x20000F11);
    span_at(590, 620, 320, 0x30000121);
    CHECK("REX screen mask: drawn inside", px(600, 320) == 7 && px(610, 320) == 7, 1);
    CHECK("REX screen mask: not outside", px(599, 320) == 0 && px(611, 320) == 0, 1);
    /* a GL window: XYWIN its origin (400, 400), its coordinates plus 2048,
       its mask the kernel's (no 2048), AUX2 0x20000FF1 */
    rex_w(0x47FC, 400 << 16 | 400);
    rex_w(0x7C, 415 << 16 | 405);
    rex_w(0x80, 420 << 16 | 400);
    rex_w(0x47A8, 0x20000FF1);
    span_at(2048, 2048 + 30, 2048, 0x30000121);
    rex_w(0x47FC, 0x08000800);
    CHECK("REX XYWIN: a GL window's pixels at its origin plus their coordinates less 2048",
          px(405, 400) == 7 && px(415, 400) == 7, 1);
    CHECK("REX XYWIN: clipped by the kernel's mask", px(404, 400) == 0 && px(416, 400) == 0 && px(0, 0) == 0, 1);
    /* clip IDs: CID 1 at 700-709 (AUX2 3: the clip ID planes), then a span
       through planes | 0xF1 | (1 << 1) << 8 (lightValidateClip()) */
    rex_w(0x47A8, 0x60000000);
    rect(700, 330, 709, 330, 1, 0x30000329);
    rex_w(0x38, 7);
    rex_w(0x7C, (uint32_t)720 << 16 | 690);
    rex_w(0x80, (uint32_t)330 << 16 | 330);
    rex_w(0x47A8, 0x200002F1);
    span_at(690, 720, 330, 0x30000121);
    CHECK("REX clip IDs: drawn where the CID planes match", px(700, 330) == 7 && px(709, 330) == 7, 1);
    CHECK("REX clip IDs: not elsewhere in the mask", px(699, 330) == 0 && px(710, 330) == 0, 1);
    /* the kernel's clip rectangles: the first mask the screen mask, the
       next ones the window's visible rectangles, a pixel in any of them */
    rex_w(0x7C, (uint32_t)760 << 16 | 730);
    rex_w(0x80, (uint32_t)335 << 16 | 335);
    rex_w(0x4790, (uint32_t)735 << 16 | 730);
    rex_w(0x4794, (uint32_t)335 << 16 | 335);
    rex_w(0x4798, (uint32_t)760 << 16 | 755);
    rex_w(0x479C, (uint32_t)335 << 16 | 335);
    rex_w(0x47A8, 0x200FFFF7);                          /* (each enabled mask its clip IDs, as the kernel's 0x2000FFF3) */
    span_at(725, 765, 335, 0x30000121);
    CHECK("REX clip rectangles: drawn in either", px(730, 335) == 7 && px(735, 335) == 7 && px(760, 335) == 7, 1);
    CHECK("REX clip rectangles: not between them, nor outside the screen mask",
          px(736, 335) == 0 && px(754, 335) == 0 && px(761, 335) == 0 && px(729, 335) == 0, 1);
    rex_w(0x47A8, 0x00000000);                          /* (no planes) */
    span_at(725, 765, 336, 0x30000121);
    CHECK("REX AUX2 planes 0: nothing drawn", px(730, 336), 0);
    rex_w(0x47A8, 0x20000000);
    /* double buffers: the high nibble (DBLDST1), the low (DBLDST0), a copy
       from the high one (DBLSRC) into the low */
    rex_w(0x04, 0x28);
    rect(800, 340, 803, 340, 5, 0x30000329);
    rex_w(0x04, 0x24);
    rect(800, 340, 803, 340, 3, 0x30000329);
    CHECK("REX double buffers: each nibble its buffer's", px(800, 340), 0x53);
    rex_w(0x04, 0x34);
    rex_w(0x0C, 810);
    rex_w(0x1C, 340);
    rex_w(0x84, 813);
    rex_w(0x88, 340);
    rex_w(0x00, 0x30080329);
    rex_w(0x834, (uint32_t)((-10 & 0xFFFF) << 16));
    rex_w(0x04, 0);
    CHECK("REX double buffers: a copy from the high nibble into the low", px(810, 340), 0x05);
    /* their display: DID 1's mode 0x033F (4-bit, the high nibble, segment
       3, its colours from 0x30), then 0x033D (the low nibble) */
    s_g.vc1_reg[0x40] = 0x10;
    s_g.vc1_reg[0x41] = 0x00;
    s_g.vc1_ram[0x1000 + 2 * 340] = 0x20;
    s_g.vc1_ram[0x1000 + 2 * 340 + 1] = 0x00;
    s_g.vc1_ram[0x2000] = 0;
    s_g.vc1_ram[0x2001] = 1;
    s_g.vc1_ram[0x2002] = 0;
    s_g.vc1_ram[0x2003] = 1;                            /* x 0: DID 1 */
    s_g.pal565[0x335] = 0x1234;
    s_g.pal565[0x333] = 0x4321;
    latch_w(0x47F0, 6, 0x0C);                           /* video, DIDs */
    lg1_render_line(&s_g, 340, line_buf());
    CHECK("LG1 picture: a 4-bit window shows its nibble from its colours' place", line_buf()[800], 0x1234);
    s_g.vc1_xmap[3] = 0x3D;
    lg1_render_line(&s_g, 340, line_buf());
    CHECK("LG1 picture: the swap's bit 1 shows the other nibble", line_buf()[800], 0x4321);
    latch_w(0x47F0, 6, 0x00);
}

/* INITFRAC (a line's start at AUX1's fraction: GL's subpixel() off) and
 * the colour compare (COLORCOMP, AUX1's LT/EQ/GT; REX3's "for antialiased
 * color index line drawing"), lg1.c's line() and pixel_put() */
static void test_lg1_frac_compare(void)
{
    rex_w(0x47FC, 0x08000800);                          /* XYWIN: screen positions */
    rex_w(0x47A8, 0x20000000);                          /* the colour planes, no masks */
    rex_w(0x08, 0x00FF0000);
    rex_w(0x78, 0);
    rex_w(0x38, 7);
    /* an x-major line from (100, y.0) to x 110, dy/dx 0.5: y.0, y.5, y+1.0,
       ... from the fraction written; with INITFRAC from y.5 (FRACTION 2) */
    int ys[3] = { 400, 404, 408 };
    uint32_t cmds[3] = { 0x30000141, 0x30040141, 0x30040141 }, aux1[3] = { 0x002, 0x002, 0x000 };
    for (int k = 0; k < 3; k++) {
        rex_w(0x04, aux1[k]);
        rex_w(0x00, cmds[k]);
        rex_w(0x10, f11(100));
        rex_w(0x20, f11(ys[k]));
        rex_w(0x18, f11(110));
        rex_w(0x830, slope(0.5, 15));
    }
    CHECK("REX line without INITFRAC: from the fraction written (x 101 still at y 400)",
          px(101, 400) == 7 && px(101, 401) == 0 && px(102, 401) == 7, 1);
    CHECK("REX line with INITFRAC: from AUX1's FRACTION (2: y 404.5, so x 101 at 405)",
          px(100, 404) == 7 && px(101, 404) == 0 && px(101, 405) == 7 && px(103, 406) == 7, 1);
    CHECK("REX line with INITFRAC and FRACTION 0: from y 408.0", px(101, 408) == 7 && px(101, 409) == 0, 1);
    rex_w(0x04, 0x002);
    rex_w(0x00, 0x30040201);                            /* y-major: x's start fraction the same way */
    rex_w(0x20, f11(500));
    rex_w(0x10, f11(300.0));
    rex_w(0x28, f11(510));
    rex_w(0x830, slope(0.5, 15));
    CHECK("REX y-major line with INITFRAC: x from 300.5", px(300, 500) == 7 && px(300, 501) == 0 && px(301, 501) == 7, 1);
    /* the compare: a row of 2, 5 and 9, a fill of 5 over it */
    rex_w(0x04, 0x000);
    rect(100, 600, 102, 600, 2, 0x30000329);
    rect(103, 600, 105, 600, 5, 0x30000329);
    rect(106, 600, 109, 600, 9, 0x30000329);
    for (int y = 601; y <= 603; y++) {
        for (int x = 100; x <= 109; x++) {
            s_g.vram[y * LG1_WIDTH + x] = px(x, 600);
        }
    }
    rex_w(0x04, 0x100);                                 /* COLORCOMPGT: where the source is greater */
    rect(100, 600, 109, 600, 5, 0x30010329);
    CHECK("REX COLORCOMP GT: written where 5 > the pixel, not elsewhere",
          px(100, 600) == 5 && px(102, 600) == 5 && px(106, 600) == 9 && px(109, 600) == 9, 1);
    rex_w(0x04, 0x040);                                 /* COLORCOMPLT */
    rect(100, 601, 109, 601, 5, 0x30010329);
    CHECK("REX COLORCOMP LT: written where 5 < the pixel", px(100, 601) == 2 && px(106, 601) == 5, 1);
    rex_w(0x04, 0x080);                                 /* COLORCOMPEQ, with XOR (6): only the 5s change */
    rect(100, 602, 109, 602, 5, 0x60010329);
    CHECK("REX COLORCOMP EQ: only equal pixels written (5 ^ 5 = 0)",
          px(100, 602) == 2 && px(103, 602) == 0 && px(105, 602) == 0 && px(106, 602) == 9, 1);
    rex_w(0x04, 0x000);
    rect(100, 603, 109, 603, 5, 0x30010329);
    CHECK("REX COLORCOMP with none of LT, EQ, GT: nothing written", px(100, 603) == 2 && px(106, 603) == 9, 1);
    rect(100, 603, 109, 603, 5, 0x30000329);
    CHECK("REX: AUX1's compare bits alone (no COLORCOMP) don't stop writes", px(100, 603) == 5 && px(106, 603) == 5, 1);
    /* double buffers: the compare on the buffer's nibble, not the byte */
    s_g.vram[604 * LG1_WIDTH + 100] = 0x93;
    s_g.vram[604 * LG1_WIDTH + 101] = 0x17;
    rex_w(0x04, 0x124);                                 /* DOUBLEBUF, DBLDST0, GT */
    rect(100, 604, 101, 604, 5, 0x30010329);
    CHECK("REX COLORCOMP, double buffers: the low nibble compared (3 < 5 written, 7 kept)",
          px(100, 604) == 0x95 && px(101, 604) == 0x17, 1);
    rex_w(0x04, 0x000);
}

/* fast_span()'s pop-up and clip ID planes against pixel_put()'s way
 * (slow_spans): random block fills (the PROM's 0x329 among them) with
 * random write masks, logic ops, screen mask 1, XYWIN, dither, shading;
 * both planes, the colour planes, the line keys and the counts the same */
static void lg1_w(lg1_t *g, uint32_t off, uint32_t v)
{
    lg1_write(g, off, 4, v);
}

static uint32_t aux_rnd(uint32_t *r)
{
    *r = *r * 1103515245u + 12345u;
    return *r >> 8;
}

static void test_lg1_aux_fast(void)
{
    static lg1_t a, b;
    static uint8_t *ma, *mb;
    if (!ma) {
        ma = malloc(LG1_MEM_BYTES);
        mb = malloc(LG1_MEM_BYTES);
    }
    lg1_init(&a, ma, NULL, NULL);
    lg1_init(&b, mb, NULL, NULL);
    a.slow_spans = true;
    uint32_t r = 12345;
    for (int i = 0; i < LG1_WIDTH * LG1_VRAM_ROWS; i++) {
        a.aux[i] = b.aux[i] = (uint8_t)aux_rnd(&r);
        a.vram[i] = b.vram[i] = (uint8_t)aux_rnd(&r);
    }
    int bad = 0;
    for (int n = 0; n < 600; n++) {
        uint32_t v[22];                                 /* (every value drawn once, the same for both) */
        for (int k = 0; k < 22; k++) {
            v[k] = aux_rnd(&r);
        }
        uint32_t en = v[0] % 4 == 0 ? 1 + v[1] % 2 : 0;
        uint32_t aux2 = (2 + v[2] % 2) << 29 | en | (v[3] % 2 ? 0x10 : 0) | (v[4] % 4 ? 0xF00 : (v[5] & 0xF00));
        uint32_t x0 = v[6] % 1100, y0 = v[7] % 820, w = v[8] % 4 ? v[9] % 64 : v[9] % 1100, h = v[10] % 40;
        uint32_t cmd = (v[11] % 3 == 0 ? 0x309u : 0x329u) | (v[12] % 4 == 0 ? (v[13] % 16) << 28 : 0) |
                       (v[14] % 4 == 0 ? 0x8000u : 0) | (v[15] % 6 == 0 ? 0x20000u : 0);
        uint32_t xstate = (v[16] % 3 ? 0xFF0000u : (v[17] & 0xFF) << 16) |
                          (v[18] % 4 ? 3u << 24 : (v[18] >> 4) % 16 << 24);
        uint32_t xywin = v[19] % 3 ? 0x08000800u : (0x07F0 + v[19] / 3 % 32) << 16 | (0x07F0 + v[19] / 96 % 32);
        uint32_t sm0 = (v[1] >> 3) % 1024 | (v[5] >> 3) % 1024 << 16, sm1 = (v[9] >> 3) % 768 | (v[10] >> 3) % 768 << 16;
        uint32_t colour = v[13] >> 4 & 0xFF, rwmask = v[17] >> 9 & 1 ? 0 : 0xFF;
        uint32_t slope = v[15] >> 4 & 1 ? 0x80000000u | (v[16] >> 4 & 0x3FFF) : v[16] >> 4 & 0x3FFF;
        lg1_t *gs[2] = { &a, &b };
        for (int k = 0; k < 2; k++) {
            lg1_t *g = gs[k];
            lg1_w(g, 0x47A8, aux2);
            lg1_w(g, 0x47FC, xywin);
            lg1_w(g, 0x7C, sm0);
            lg1_w(g, 0x80, sm1);
            lg1_w(g, 0x08, xstate);
            lg1_w(g, 0x78, rwmask);
            lg1_w(g, 0x0C, x0);
            lg1_w(g, 0x1C, y0);
            lg1_w(g, 0x84, x0 + w);
            lg1_w(g, 0x88, y0 + h);
            if (v[20] % 2) {
                lg1_w(g, 0x3C, colour << 11 | (v[21] & 0x7FF));     /* (COLORREDF: a fraction the dither shows) */
            } else {
                lg1_w(g, 0x38, colour);
            }
            lg1_w(g, 0x50, slope);
            lg1_w(g, 0x00, cmd);
            lg1_read(g, 0x800, 4);                      /* GO */
        }
        if (memcmp(a.aux, b.aux, LG1_WIDTH * LG1_VRAM_ROWS) || memcmp(a.vram, b.vram, LG1_WIDTH * LG1_VRAM_ROWS) ||
            memcmp(a.line_ver, b.line_ver, sizeof(a.line_ver)) || a.pixels != b.pixels ||
            memcmp(a.cur_color, b.cur_color, sizeof(a.cur_color))) {
            if (bad++ < 3) {
                printf("  aux fill %d differs: cmd %08X aux2 %08X xstate %08X (%u,%u) %ux%u pixels %u/%u\n", n, cmd,
                       aux2, xstate, x0, y0, w, h, a.pixels, b.pixels);
            }
            memcpy(b.aux, a.aux, LG1_WIDTH * LG1_VRAM_ROWS);
            memcpy(b.line_ver, a.line_ver, sizeof(a.line_ver));
            memcpy(b.cur_color, a.cur_color, sizeof(a.cur_color));
            b.pixels = a.pixels;
        }
    }
    CHECK("LG1: the pop-up and clip ID planes' fast fills as pixel_put()'s, 600 random", bad, 0);
}

/* The presenter's copies take only the planes a row's drawing changed
 * (line_ver, aux_ver): after random fills in the colour, pop-up and clip ID
 * planes, each followed by a retrace, the latest copy is the board's rows */
static void test_lg1_frame_planes(void)
{
    static lg1_t g;
    uint8_t *mem = malloc(LG1_MEM_BYTES), *fmem = malloc(LG1_FRAME_BYTES);
    lg1_init(&g, mem, NULL, NULL);
    uint32_t r = 777;
    for (int i = 0; i < LG1_WIDTH * LG1_VRAM_ROWS; i++) {
        g.aux[i] = (uint8_t)aux_rnd(&r);
        g.vram[i] = (uint8_t)aux_rnd(&r);
    }
    lg1_frames(&g, fmem);
    int bad = 0;
    for (int n = 0; n < 200; n++) {
        uint32_t plane = 1 + aux_rnd(&r) % 3, x0 = aux_rnd(&r) % 1024, y0 = aux_rnd(&r) % 768;
        uint32_t w = aux_rnd(&r) % 300, h = aux_rnd(&r) % (n % 10 == 0 ? 768 : 40);
        lg1_w(&g, 0x47A8, plane << 29);                 /* (AUX2: the planes, no screen masks) */
        lg1_w(&g, 0x47FC, 0x08000800u);
        lg1_w(&g, 0x08, 0xFF0000u | 3u << 24);          /* (XSTATE: every plane written, SOURCE) */
        lg1_w(&g, 0x0C, x0);
        lg1_w(&g, 0x1C, y0);
        lg1_w(&g, 0x84, x0 + w);
        lg1_w(&g, 0x88, y0 + h);
        lg1_w(&g, 0x38, aux_rnd(&r) & 0xFF);
        lg1_w(&g, 0x00, n % 3 ? 0x329u : 0x309u);
        lg1_read(&g, 0x800, 4);                         /* GO */
        if (n % 7 == 3) {
            continue;                                   /* (two drawings before a retrace now and then) */
        }
        lg1_vblank(&g);
        lg1_frame_t *f = &g.frame[g.frame_state & 3];
        int differ = memcmp(f->vram, g.vram, LG1_WIDTH * LG1_HEIGHT) != 0;
        for (int y = 0; y < LG1_HEIGHT && !differ; y++) {   /* (the pop-up planes packed, the rows' flags) */
            int any = 0;
            for (int x = 0; x < LG1_WIDTH; x++) {
                int pup = g.aux[y * LG1_WIDTH + x] & 3;
                any |= pup;
                differ |= ((f->pup[y * LG1_PUP_ROW + x / 4] >> (2 * (x & 3))) & 3) != pup;
            }
            differ |= !f->pup_any[y] != !any;
        }
        if (differ) {
            if (bad++ < 3) {
                printf("  copy after fill %d (planes %u, %u,%u %ux%u) differs\n", n, plane, x0, y0, w, h);
            }
            memcpy(f->vram, g.vram, LG1_WIDTH * LG1_HEIGHT);
            for (int y = 0; y < LG1_HEIGHT; y++) {
                f->pup_any[y] = 0;
                for (int x = 0; x < LG1_WIDTH; x += 4) {
                    const uint8_t *a = &g.aux[y * LG1_WIDTH + x];
                    f->pup[y * LG1_PUP_ROW + x / 4] = (uint8_t)((a[0] & 3) | (a[1] & 3) << 2 | (a[2] & 3) << 4 |
                                                                (a[3] & 3) << 6);
                    f->pup_any[y] |= f->pup[y * LG1_PUP_ROW + x / 4];
                }
            }
        }
    }
    CHECK("LG1: the presenter's copies take the planes drawn, 200 random fills", bad, 0);
    free(mem);
    free(fmem);
}

/* A copy shows what the board does: every row rendered from the latest copy
 * (its pop-up planes packed) the same as from the board itself, after
 * random fills of the colour, pop-up and clip ID planes, with display IDs
 * off and on (a row of pop-up pixels, rows without) */
static void test_lg1_frame_render(void)
{
    static lg1_t g;
    uint8_t *mem = malloc(LG1_MEM_BYTES), *fmem = malloc(LG1_FRAME_BYTES);
    static uint16_t live[LG1_WIDTH], copy[LG1_WIDTH];
    lg1_init(&g, mem, NULL, NULL);
    lg1_write(&g, 0x47EC, 4, 6);                        /* the video on (VC1 system control) */
    lg1_write(&g, 0x47F0, 4, 0x04);
    lg1_write(&g, 0x4FF0, 4, 0x04);
    uint32_t r = 4242;
    for (int i = 0; i < 1024 + 16; i++) {
        g.pal565[i] = (uint16_t)aux_rnd(&r);
    }
    for (int i = 0; i < (int)sizeof(g.vc1_xmap); i++) {
        g.vc1_xmap[i] = (uint8_t)aux_rnd(&r);           /* (the DIDs' modes) */
    }
    for (int i = 0; i < LG1_VC1_RAM; i++) {
        g.vc1_ram[i] = (uint8_t)aux_rnd(&r);            /* (DID tables: random runs along the rows) */
    }
    g.vc1_ram_ver++;
    g.pal_ver++;
    for (int i = 0; i < LG1_WIDTH * LG1_VRAM_ROWS; i++) {
        g.vram[i] = (uint8_t)aux_rnd(&r);
        g.aux[i] = (uint8_t)(aux_rnd(&r) % 7 ? aux_rnd(&r) & 0x0C : aux_rnd(&r) & 0x0F);    /* (pop-up pixels few) */
    }
    for (int y = 100; y < 140; y++) {
        for (int x = 0; x < LG1_WIDTH; x++) {
            g.aux[y * LG1_WIDTH + x] &= 0x0C;           /* (rows without pop-up pixels) */
        }
    }
    lg1_frames(&g, fmem);
    int bad = 0, rows_pup = 0, rows_none = 0;
    for (int n = 0; n < 40; n++) {
        uint32_t plane = 1 + aux_rnd(&r) % 3, x0 = aux_rnd(&r) % 1024, y0 = aux_rnd(&r) % 768;
        uint32_t w = aux_rnd(&r) % 300, h = aux_rnd(&r) % 200;
        lg1_w(&g, 0x47A8, plane << 29);
        lg1_w(&g, 0x47FC, 0x08000800u);
        lg1_w(&g, 0x08, 0xFF0000u | 3u << 24);
        lg1_w(&g, 0x0C, x0);
        lg1_w(&g, 0x1C, y0);
        lg1_w(&g, 0x84, x0 + w);
        lg1_w(&g, 0x88, y0 + h);
        lg1_w(&g, 0x38, aux_rnd(&r) & 0xFF);
        lg1_w(&g, 0x00, 0x329u);
        lg1_read(&g, 0x800, 4);                         /* GO */
        g.vc1_sysctl = (uint8_t)(n & 1 ? g.vc1_sysctl | 0x08 : g.vc1_sysctl & ~0x08);   /* (DIDs on, off) */
        lg1_vblank(&g);
        lg1_signature(&g);
        for (int y = 0; y < LG1_HEIGHT; y++) {
            memset(copy, 0x55, sizeof(copy));
            memset(live, 0xAA, sizeof(live));
            lg1_render_line(&g, y, copy);
            g.framed = false;
            lg1_render_line(&g, y, live);
            g.framed = true;
            if (memcmp(copy, live, sizeof(live)) && bad++ < 3) {
                printf("  row %d after fill %d differs\n", y, n);
            }
            const lg1_frame_t *f = &g.frame[(g.frame_state >> 2) & 3];
            rows_pup += f->pup_any[y] != 0;
            rows_none += f->pup_any[y] == 0;
        }
    }
    CHECK("LG1: rows rendered from a copy as from the board, 40 random fills", bad, 0);
    CHECK("LG1: ... rows with pop-up pixels and rows without among them", rows_pup > 1000 && rows_none > 1000, 1);
    free(mem);
    free(fmem);
}

/* The presenter's copies (lg1_frames()): what it shows changes only at a
 * retrace and its next pass; a copy it shows stays as it was while the
 * board goes on (a GL buffer swap in the middle of its pass) */
static void test_lg1_frames(void)
{
    static lg1_t g;
    uint8_t *mem = malloc(LG1_MEM_BYTES), *fmem = malloc(LG1_FRAME_BYTES);
    uint16_t line[LG1_WIDTH];
    lg1_init(&g, mem, NULL, NULL);
    lg1_frames(&g, fmem);
    lg1_write(&g, 0x47EC, 4, 6);                        /* the video on (VC1 system control) */
    lg1_write(&g, 0x47F0, 4, 0x04);
    lg1_write(&g, 0x4FF0, 4, 0x04);
    g.pal565[0x05] = 0x1111;
    g.pal565[0x09] = 0x2222;
    g.pal565[0x00] = 0x0000;
    g.pal_ver++;
    lg1_write(&g, 0x08, 4, 0x00FF0000);
    lg1_write(&g, 0x38, 4, 5);
    lg1_write(&g, 0x0C, 4, 200);
    lg1_write(&g, 0x1C, 4, 50);
    lg1_write(&g, 0x84, 4, 200);
    lg1_write(&g, 0x00, 4, 0x30000121);
    lg1_read(&g, 0x800, 4);                             /* pixels of colour 5 at (200, 50), */
    lg1_write(&g, 0x0C, 4, 100);
    lg1_write(&g, 0x1C, 4, 50);
    lg1_write(&g, 0x84, 4, 100);
    lg1_read(&g, 0x800, 4);                             /* (100, 50) */
    lg1_signature(&g);
    lg1_render_line(&g, 50, line);
    CHECK("LG1 frames: nothing before the first retrace", line[100], 0);
    lg1_vblank(&g);
    lg1_render_line(&g, 50, line);
    CHECK("LG1 frames: the copy shown only from the presenter's next pass", line[100], 0);
    uint32_t sig = lg1_signature(&g);
    lg1_render_line(&g, 50, line);
    CHECK("LG1 frames: the retrace's copy in the next pass", line[100], 0x1111);
    uint32_t key = lg1_line_key(&g, 50), key_other = lg1_line_key(&g, 51);
    /* the board goes on in the pass: a new colour, a retrace (its copy into
       the other one), the palette changed */
    lg1_write(&g, 0x38, 4, 9);
    lg1_write(&g, 0x0C, 4, 100);
    lg1_write(&g, 0x1C, 4, 50);
    lg1_read(&g, 0x800, 4);
    lg1_vblank(&g);
    g.pal565[0x05] = 0x7777;
    g.pal_ver++;
    lg1_render_line(&g, 50, line);
    CHECK("LG1 frames: the pass's copy stays as it was", line[100] == 0x1111 && lg1_line_key(&g, 50) == key, 1);
    CHECK("LG1 frames: a new signature for the next pass", lg1_signature(&g) != sig, 1);
    lg1_render_line(&g, 50, line);
    CHECK("LG1 frames: the next pass shows the last retrace's copy", line[100], 0x2222);
    CHECK("LG1 frames: its palette as that retrace found it", line[200], 0x1111);
    CHECK("LG1 frames: the changed row's key changed", lg1_line_key(&g, 50) != key, 1);
    CHECK("LG1 frames: an unchanged row's key the same in the other copy", lg1_line_key(&g, 51), key_other);
    lg1_vblank(&g);
    lg1_signature(&g);
    lg1_render_line(&g, 50, line);
    CHECK("LG1 frames: the palette changed since, at the next retrace", line[200], 0x7777);
    CHECK("LG1 frames: a row changed two copies ago in this copy too", line[100], 0x2222);
    free(mem);
    free(fmem);
}

static void test_lg1(void)
{
    uint8_t *mem = malloc(LG1_MEM_BYTES);
    lg1_init(&s_g, mem, NULL, NULL);
    CHECK("LG1: XYWIN at reset (NetBSD's probe)", rex_r(0x47FC), 0x08000800);
    CHECK("LG1: never busy", rex_r(0x47F8) & 1, 0);
    /* the PROM's probe and register test: writes, three GO NOPs, a read */
    rex_w(0x0C, 0x12345678);
    rex_w(0x00, 0);
    CHECK("LG1: XSTARTI 0x12345678 reads 0x033C0000 at XSTART (the PROM's probe)", rex_r(0x14), 0x033C0000);
    rex_w(0x0C, 0xFFFFFFFF);
    CHECK("LG1: XSTARTI keeps 12 bits", rex_r(0x14), 0xFFFu << 15);
    rex_w(0x84, 0xAAAAAAAA);
    CHECK("LG1: XENDI to XENDF: 12 bits << 11", rex_r(0x18), 0xAAAu << 11);
    rex_w(0x38, 0x55555555);
    CHECK("LG1: COLORREDI to COLORREDF: 8 bits << 11", rex_r(0x3C), 0x55u << 11);
    rex_w(0x47EC, 0xFFFFFFFF);
    CHECK("LG1: CFGSEL three bits", rex_r(0x47EC), 7);
    rex_w(0x04, 0xFFFFFFFF);
    CHECK("LG1: AUX1 ten bits", rex_r(0x04), 0x3FF);
    rex_w(0x04, 0);                                     /* (no double buffers: the PROM's AUX1) */
    rex_w(0x47FC, 0xFFFFFFFF);
    CHECK("LG1: XYWIN 0x0FFF0FFF", rex_r(0x47FC), 0x0FFF0FFF);
    rex_w(0x47FC, 0x08000800);                          /* (as the PROM and the X server draw: screen positions) */
    rex_w(0x47E4, 0xA5);
    CHECK("LG1: WCLOCK keeps its byte", rex_r(0x47E4), 0xA5);
    rex_w(0x47EC, 4);
    rex_r(0x4FE4);
    CHECK("LG1: the revision after a GO read of WCLOCKREV (an LG1: below 2)", rex_r(0x47E4) & 7, 1);
    /* the VC1: its address (select 5, 4), registers by byte, the high bytes masked */
    latch_w(0x47F0, 5, 0x00);
    latch_w(0x47F0, 4, 0x22);
    latch_w(0x47F0, 0, 0xFF);
    latch_w(0x47F0, 0, 0xFF);
    latch_w(0x47F0, 5, 0x00);
    latch_w(0x47F0, 4, 0x22);
    CHECK("VC1: register 0x22 (11 bits): its high byte", latch_r(0x47F0, 0), 0x07);
    CHECK("VC1: and its low byte (the address counts on)", latch_r(0x47F0, 0), 0xFF);
    latch_w(0x47F0, 5, 0x08);
    latch_w(0x47F0, 4, 0x00);
    latch_w(0x47F0, 2, 0x12);
    latch_w(0x47F0, 2, 0x34);
    CHECK("VC1: its RAM, the address counting on", s_g.vc1_ram[0x800] == 0x12 && s_g.vc1_ram[0x801] == 0x34, 1);
    latch_w(0x47F0, 6, 0x04);
    CHECK("VC1: the video on (system control bit 2)", lg1_video_on(&s_g), 1);
    /* the Bt479 through the latch: 8-bit mode (command register 1, CR11), colour 0x10 */
    latch_w(0x47E8, 0, 0x83);
    latch_w(0x47E8, 6, 0x08);
    latch_w(0x47E8, 0, 0x10);
    latch_w(0x47E8, 1, 0xF8);
    latch_w(0x47E8, 1, 0x00);
    latch_w(0x47E8, 1, 0x80);
    CHECK("Bt479: the address counted on after blue", latch_r(0x47E8, 0), 0x11);
    latch_w(0x47E8, 3, 0x10);
    CHECK("Bt479: red read back", latch_r(0x47E8, 1), 0xF8);
    CHECK("Bt479: green", latch_r(0x47E8, 1), 0x00);
    CHECK("Bt479: blue", latch_r(0x47E8, 1), 0x80);
    latch_w(0x47E8, 0, 0x83);
    latch_w(0x47E8, 6, 0x00);                           /* 6-bit mode */
    latch_w(0x47E8, 0, 0x11);
    latch_w(0x47E8, 1, 0x3F);
    latch_w(0x47E8, 1, 0x3F);
    latch_w(0x47E8, 1, 0x3F);
    CHECK("Bt479: 6-bit colours scaled to 8", s_g.palette[0x11][1], 0xFF);
    /* a fill: (10, 5)-(19, 8) inclusive, colour 0x10 */
    uint32_t key = lg1_line_key(&s_g, 6), key_off = lg1_line_key(&s_g, 20);
    rect(10, 5, 19, 8, 0x10, 0x30000329);
    CHECK("REX fill: its corner", px(10, 5), 0x10);
    CHECK("REX fill: the far corner (inclusive)", px(19, 8), 0x10);
    CHECK("REX fill: not beyond XEND", px(20, 6), 0);
    CHECK("REX fill: not beyond YEND", px(12, 9), 0);
    CHECK("REX fill: the row's key changed", lg1_line_key(&s_g, 6) != key, 1);
    CHECK("REX fill: another row's didn't", lg1_line_key(&s_g, 20), key_off);
    uint16_t line[LG1_WIDTH];
    lg1_render_line(&s_g, 6, line);
    CHECK("LG1 picture: the palette's colour (F8 00 80 as RGB565)", line[12], 0xF810);
    /* a copy: to (40, 5) from (10, 5): XYMOVE (dx, dy) = source - destination */
    rex_w(0x0C, 40);
    rex_w(0x1C, 5);
    rex_w(0x84, 49);
    rex_w(0x88, 8);
    rex_w(0x00, 0x30080329);
    rex_w(0x834, (uint32_t)((-30 & 0xFFFF) << 16));
    CHECK("REX copy: the rectangle copied", px(40, 5) == 0x10 && px(49, 8) == 0x10, 1);
    CHECK("REX copy: no more", px(50, 5) == 0 && px(40, 9) == 0, 1);
    /* a copy downwards: to (10, 20) from (10, 5) */
    rex_w(0x0C, 10);
    rex_w(0x1C, 20);
    rex_w(0x84, 19);
    rex_w(0x88, 23);
    rex_w(0x00, 0x30080329);
    rex_w(0x834, (uint32_t)(-15 & 0xFFFF));
    CHECK("REX copy: dy's sign (the source above)", px(10, 20) == 0x10 && px(19, 23) == 0x10 && px(10, 24) == 0, 1);
    /* overlapping copy within a row: moved right by 2 */
    for (int i = 0; i < 4; i++) {
        rect(100 + i, 50, 100 + i, 50, (uint8_t)(1 + i), 0x30000329);
    }
    rex_w(0x0C, 102);
    rex_w(0x1C, 50);
    rex_w(0x84, 105);
    rex_w(0x88, 50);
    rex_w(0x00, 0x30080329);
    rex_w(0x834, (uint32_t)((-2 & 0xFFFF) << 16));
    CHECK("REX copy: an overlap to the right reads the source first", px(104, 50) == 3 && px(105, 50) == 4, 1);
    /* the X server's tile doubling (rexTileRects()): rows right to left,
       XSTARTI past XENDI, the source a tile's width to the left (XSTATE's
       logic op, command 0x00080329) */
    for (int i = 0; i < 4; i++) {
        rect(500 + i, 80, 500 + i, 81, (uint8_t)(1 + i), 0x30000329);
    }
    rex_w(0x08, 0x23FF0000);
    for (int w = 4; w <= 8; w *= 2) {
        rex_w(0x0C, (uint32_t)(500 + 2 * w - 1));
        rex_w(0x84, (uint32_t)(500 + w));
        rex_w(0x1C, 80);
        rex_w(0x88, 81);
        rex_w(0x00, 0x00080329);
        rex_w(0x834, (uint32_t)((-w & 0xFFFF) << 16));
    }
    rex_w(0x08, 0x00FF0000);
    bool tiled = true;
    for (int x = 500; x < 516; x++) {
        tiled &= px(x, 80) == 1 + (x - 500) % 4 && px(x, 81) == 1 + (x - 500) % 4;
    }
    CHECK("REX copy right to left (XSTART past XEND): the tile doubled", tiled, 1);
    CHECK("REX copy right to left: not past XEND", px(516, 80) == 0 && px(499, 80) == 0, 1);
    /* glyph rows: ZPATTERN with GO, MSB first, ZOPAQUE's COLORBACK, rows from
       YSTART towards YEND (the PROM's: downwards in y), x back at XSTART */
    rex_w(0x0C, 200);
    rex_w(0x1C, 30);
    rex_w(0x84, 207);
    rex_w(0x88, 0);
    rex_w(0x38, 5);
    rex_w(0x5C, 9);
    rex_w(0x800, 0);                                    /* GO NOP: the position */
    rex_w(0x00, 0x308005B9);
    rex_w(0x860, 0x81000000);
    rex_w(0x860, 0x42000000);
    CHECK("REX glyph: row 1, first bit", px(200, 30), 5);
    CHECK("REX glyph: row 1, ZOPAQUE background", px(201, 30), 9);
    CHECK("REX glyph: row 1, eighth bit", px(207, 30), 5);
    CHECK("REX glyph: stops at XEND", px(208, 30), 0);
    CHECK("REX glyph: row 2 a row lower in y", px(201, 29) == 5 && px(200, 29) == 9, 1);
    rex_w(0x00, 0x300005A9);                            /* (no ZOPAQUE: transparent) */
    rex_w(0x860, 0x80000000);
    CHECK("REX glyph: transparent where clear", px(200, 28) == 5 && px(201, 28) == 0, 1);
    /* logic op XOR (6), the write mask */
    rect(10, 5, 10, 5, 0x11, 0x60000329);
    CHECK("REX logic op 6: XOR", px(10, 5), 0x10 ^ 0x11);
    rex_w(0x08, 0x000F0000);
    rect(11, 5, 11, 5, 0xFF, 0x30000329);
    CHECK("REX write mask (XSTATE 23:16): the low planes only", px(11, 5), 0x1F);
    rex_w(0x08, 0x00FF0000);
    /* the X server's way: command 0x329 (no logic op), XSTATE the colour
       (7:0), the write mask (23:16) and the logic op (27:24) */
    rex_w(0x0C, 300);
    rex_w(0x1C, 40);
    rex_w(0x84, 303);
    rex_w(0x88, 41);
    rex_w(0x00, 0x00000329);
    rex_w(0x08, 0x03FF0034);
    rex_w(0x888, 41);
    CHECK("REX fill, XSTATE's colour and logic op 3", px(300, 40) == 0x34 && px(303, 41) == 0x34, 1);
    rex_w(0x08, 0x06FF0004);                            /* XOR */
    rex_w(0x0C, 300);
    rex_w(0x1C, 40);                                    /* (the last block left YSTART past YEND) */
    rex_w(0x888, 41);
    CHECK("REX fill, XSTATE's logic op 6", px(301, 40), 0x30);
    /* the pop-up planes (AUX2 2): not the colour planes; shown as overlays */
    rex_w(0x47A8, 0x40000000);
    rex_w(0x08, 0x03FF0002);
    rex_w(0x0C, 300);
    rex_w(0x1C, 40);
    rex_w(0x888, 41);
    rex_w(0x47A8, 0x20000000);
    CHECK("REX pop-up planes: the colour planes kept", px(300, 40), 0x30);
    CHECK("REX pop-up planes: written", s_g.aux[40 * LG1_WIDTH + 300] & 3, 2);
    latch_w(0x47E8, 0, 0x83);
    latch_w(0x47E8, 6, 0x08);                           /* 8-bit colours */
    latch_w(0x47E8, 0, 0x82);
    latch_w(0x47E8, 6, 0x30);                           /* command register 0: palette segment 3 */
    latch_w(0x47E8, 0, 0x12);                           /* the pop-up value 2's colour: green */
    latch_w(0x47E8, 1, 0x00);
    latch_w(0x47E8, 1, 0xFF);
    latch_w(0x47E8, 1, 0x00);
    latch_w(0x47E8, 0, 0x21);                           /* the cursor's plane 0 colour: red */
    latch_w(0x47E8, 1, 0xFF);
    latch_w(0x47E8, 1, 0x00);
    latch_w(0x47E8, 1, 0x00);
    latch_w(0x47E8, 0, 0x82);
    latch_w(0x47E8, 6, 0x00);
    latch_w(0x47F0, 6, 0x04);
    lg1_render_line(&s_g, 40, line);
    CHECK("LG1 picture: a pop-up pixel in palette segment 3's 0x10 | value", line[300], 0x07E0);
    /* the cursor: plane 0's pixel at (cursor x - 140, cursor y - 39) */
    latch_w(0x47F0, 5, 0x0A);
    latch_w(0x47F0, 4, 0x00);
    latch_w(0x47F0, 2, 0x80);                           /* row 0: its first pixel in plane 0 */
    latch_w(0x47F0, 5, 0x00);
    latch_w(0x47F0, 4, 0x20);
    latch_w(0x47F0, 0, 0x0A);                           /* the entry pointer 0x0A00 */
    latch_w(0x47F0, 0, 0x00);
    latch_w(0x47F0, 0, (600 + 140) >> 8);               /* x 600 */
    latch_w(0x47F0, 0, (600 + 140) & 0xFF);
    latch_w(0x47F0, 0, (100 + 39) >> 8);                /* y 100 */
    latch_w(0x47F0, 0, (100 + 39) & 0xFF);
    uint32_t ck = lg1_line_key(&s_g, 100);
    latch_w(0x47F0, 6, 0x24);                           /* video and cursor on */
    CHECK("LG1 cursor: its row's key changed as it showed", lg1_line_key(&s_g, 100) != ck, 1);
    lg1_render_line(&s_g, 100, line);
    CHECK("LG1 cursor: its pixel in palette segment 3's 0x21", line[600], 0xF800);
    CHECK("LG1 cursor: transparent elsewhere", line[601], 0);
    uint32_t sig = lg1_signature(&s_g);
    latch_w(0x47F0, 5, 0x00);
    latch_w(0x47F0, 4, 0x22);
    latch_w(0x47F0, 0, (601 + 140) >> 8);               /* x 601: nothing drawn, the pointer moved */
    latch_w(0x47F0, 0, (601 + 140) & 0xFF);
    CHECK("LG1 cursor: a move changes the picture's signature (the runtimes redraw by it)",
          lg1_signature(&s_g) != sig, 1);
    latch_w(0x47F0, 6, 0x00);
    /* host data: a word's pixels; with STOPONX repeated to XEND (no
       XYCONTINUE: from XSAVE, the last XSTART) */
    rex_w(0x0C, 400);
    rex_w(0x1C, 60);
    rex_w(0x84, 409);
    rex_w(0x08, 0x03FF0000);
    rex_w(0x00, 0x00200121);
    rex_w(0x870, 0x01020304);
    CHECK("REX host data repeated to XEND", px(400, 60) == 1 && px(403, 60) == 4 && px(404, 60) == 1 &&
          px(409, 60) == 2 && px(410, 60) == 0, 1);
    rex_w(0x1C, 61);
    rex_w(0x870, 0x05050505);
    CHECK("REX host data: the next row from XSAVE", px(400, 61) == 5 && px(409, 61) == 5, 1);
    /* an image upload: a block, four pixels a GO, rows wrapping at XEND */
    rex_w(0x0C, 420);
    rex_w(0x1C, 70);
    rex_w(0x84, 427);
    rex_w(0x88, 71);
    rex_w(0x00, 0x302000A9);
    for (uint32_t i = 0; i < 4; i++) {
        rex_w(0x870, 0x10101010 * (i + 1));
    }
    CHECK("REX image upload: row 1", px(420, 70) == 0x10 && px(424, 70) == 0x20 && px(427, 70) == 0x20, 1);
    CHECK("REX image upload: row 2 from XSAVE", px(420, 71) == 0x30 && px(427, 71) == 0x40, 1);
    /* a host read: opcode 3, RWAUX1's GO reads, the first a pipeline's */
    rex_w(0x0C, 420);
    rex_w(0x1C, 70);
    rex_w(0x84, 427);
    rex_w(0x00, 0x30200023);
    rex_r(0x870);
    CHECK("REX host read: the second read gives the pixels", rex_r(0x870), 0x10101010);
    CHECK("REX host read: and on", rex_r(0x870), 0x20202020);
    test_lg1_gl();
    test_lg1_frac_compare();
    /* video off: black */
    latch_w(0x47F0, 6, 0x00);
    lg1_render_line(&s_g, 6, line);
    CHECK("LG1 picture: black with the video off", line[12], 0);
    free(mem);
}

int main(void)
{
    test_pit();
    test_rtc();
    test_eeprom();
    test_wd();
    test_wd_bus();
    test_escc();
    test_kbd();
    test_kbd_sound();
    test_lg1();
    test_lg1_frames();
    test_lg1_aux_fast();
    test_lg1_frame_planes();
    test_lg1_frame_render();
    printf("chips: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed ? 1 : 0;
}
