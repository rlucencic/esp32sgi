/*
 * The DP8573A real-time clock (dp8573.h), from National's data sheet: the
 * register map (Table III), the control and status register bit map, the
 * counters' sequences (day of month, month and day of week roll over to 1,
 * the rest to 0; February 29th while the leap year counter is 0).
 */
#include <string.h>
#include "dp8573.h"

enum {
    MSR = 0x00, R1 = 0x01, R2 = 0x02, R3 = 0x03, R4 = 0x04,
    HUND = 0x05, SEC = 0x06, MIN = 0x07, HOUR = 0x08, MDAY = 0x09, MON = 0x0A, YEAR = 0x0B,
    RAM0C = 0x0C, RAM0D = 0x0D, WDAY = 0x0E, SAVE = 0x19,
};

/* The RS = 1 block (page1[]): 1 real time mode, 2 output mode, 3 interrupt control 0, 4 ... 1 */
#define RTMR_LEAP       0x03
#define RTMR_12H        0x04
#define RTMR_START      0x08

/* Periodic flags (and interrupt control 0's enables) */
#define PF_MIN          0x01
#define PF_10S          0x02
#define PF_SEC          0x04
#define PF_100MS        0x08
#define PF_10MS         0x10
#define PF_1MS          0x20

static inline int bcd2(uint8_t v)
{
    return (v >> 4) * 10 + (v & 15);
}

static inline uint8_t tobcd(int v)
{
    return (uint8_t)((v / 10) << 4 | (v % 10));
}

static int month_days(const dp8573_t *c, int month)
{
    static const uint8_t days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month == 2 && (c->page1[1] & RTMR_LEAP) == 0) {
        return 29;
    }
    return month >= 1 && month <= 12 ? days[month - 1] : 31;
}

/* One day on: day of month, month, year, the leap year counter, the day of the week */
static void next_day(dp8573_t *c)
{
    int wday = bcd2(c->ram[WDAY]);
    c->ram[WDAY] = tobcd(wday >= 7 ? 1 : wday + 1);
    int mday = bcd2(c->ram[MDAY]), mon = bcd2(c->ram[MON]);
    if (mday < month_days(c, mon)) {
        c->ram[MDAY] = tobcd(mday + 1);
        return;
    }
    c->ram[MDAY] = 0x01;
    if (mon < 12) {
        c->ram[MON] = tobcd(mon + 1);
        return;
    }
    c->ram[MON] = 0x01;                                 /* December 31st: a new year */
    c->ram[YEAR] = tobcd((bcd2(c->ram[YEAR]) + 1) % 100);
    c->page1[1] = (uint8_t)((c->page1[1] & ~RTMR_LEAP) | ((c->page1[1] + 1) & RTMR_LEAP));
}

/* Whole seconds on (the periodic flags as the counters roll) */
static void add_seconds(dp8573_t *c, uint64_t s)
{
    while (s) {
        int sec = bcd2(c->ram[SEC]);
        uint64_t to_min = (uint64_t)(60 - sec);
        if (s < to_min) {
            if ((sec + (int)s) / 10 != sec / 10) {
                c->pfr |= PF_10S;
            }
            c->ram[SEC] = tobcd(sec + (int)s);
            return;
        }
        s -= to_min;
        c->ram[SEC] = 0;
        c->pfr |= PF_10S | PF_MIN;
        int min = bcd2(c->ram[MIN]);
        if (min < 59) {
            c->ram[MIN] = tobcd(min + 1);
            continue;
        }
        c->ram[MIN] = 0;
        uint8_t h = c->ram[HOUR];
        if (c->page1[1] & RTMR_12H) {                   /* 1-12, D7 PM: 11 -> 12 toggles AM/PM */
            int hh = bcd2(h & 0x1F);
            bool pm = (h & 0x80) != 0;
            if (hh == 11) {
                c->ram[HOUR] = (uint8_t)(0x12 | (pm ? 0 : 0x80));
                if (pm) {
                    next_day(c);
                }
            } else {
                c->ram[HOUR] = (uint8_t)(tobcd(hh >= 12 ? 1 : hh + 1) | (pm ? 0x80 : 0));
            }
        } else if (bcd2(h) < 23) {
            c->ram[HOUR] = tobcd(bcd2(h) + 1);
        } else {
            c->ram[HOUR] = 0;
            next_day(c);
        }
    }
}

/* The counters caught up with `now` */
static void catch_up(dp8573_t *c, uint64_t now)
{
    if (now <= c->base) {
        return;
    }
    if (!c->running) {
        c->base = now;
        return;
    }
    /* frac: hundredths of time units past the last 1/100 s */
    uint64_t acc = (now - c->base) * 100 + c->frac;
    uint64_t ticks = acc / c->hz;
    uint64_t ms_before = c->frac * 10 / c->hz;          /* (milliseconds into the 1/100 s) */
    c->frac = acc % c->hz;
    c->base = now;
    if (ticks || c->frac * 10 / c->hz != ms_before) {
        c->pfr |= PF_1MS;
    }
    if (!ticks) {
        return;
    }
    c->pfr |= PF_10MS;
    int hund = bcd2(c->ram[HUND]);
    uint64_t total = (uint64_t)hund + ticks;
    if (ticks >= 10 || hund / 10 != (int)(total % 100) / 10 || total >= 100) {
        c->pfr |= PF_100MS;
    }
    c->ram[HUND] = tobcd((int)(total % 100));
    if (total >= 100) {
        c->pfr |= PF_SEC;
        add_seconds(c, total / 100);
    }
    if (c->pfr & c->page1[3] & 0x3F) {                  /* a periodic flag enabled: its interrupt */
        c->ram[MSR] |= 0x04;
    }
}

/* Days since 1970-01-01 to the civil date (proleptic Gregorian) */
static void civil(int64_t days, int *y, int *m, int *d)
{
    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    int64_t doe = days - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

void dp8573_init(dp8573_t *c, uint64_t hz, int64_t epoch, int year_base, uint64_t now)
{
    memset(c, 0, sizeof(*c));
    c->hz = hz;
    c->base = now;
    if (epoch < 0) {                                     /* a new clock: stopped, the oscillator failed */
        c->osc_fail = true;
        c->ram[MDAY] = c->ram[MON] = c->ram[WDAY] = 0x01;
        return;
    }
    int64_t days = epoch / 86400, s = epoch % 86400;
    int y, m, d;
    civil(days, &y, &m, &d);
    c->ram[SEC] = tobcd((int)(s % 60));
    c->ram[MIN] = tobcd((int)(s / 60 % 60));
    c->ram[HOUR] = tobcd((int)(s / 3600));
    c->ram[MDAY] = tobcd(d);
    c->ram[MON] = tobcd(m);
    c->ram[YEAR] = tobcd(((y - year_base) % 100 + 100) % 100);
    c->ram[WDAY] = tobcd((int)((days + 4) % 7) + 1);    /* 1970-01-01 was a Thursday; Sunday is 1 */
    c->page1[1] = (uint8_t)(RTMR_START | (y % 4));     /* years since the last leap year */
    c->running = true;
}

uint8_t dp8573_read(dp8573_t *c, int reg, uint64_t now)
{
    reg &= 31;
    catch_up(c, now);
    bool rs = (c->ram[MSR] & 0x40) != 0;
    switch (reg) {
    case MSR: {
        uint8_t v = c->ram[MSR] & ~0x03;
        return (uint8_t)(v | ((v & 0x0C) ? 0x01 : 0));  /* (D1, power fail: PFAIL never low) */
    }
    case R1:
    case R2:
        return rs ? c->page1[reg] : 0;                  /* (RS = 0: not available) */
    case R3:
        if (rs) {
            return c->page1[3];
        } else {
            uint8_t v = (uint8_t)((c->pfr & 0xBF) | (c->osc_fail ? 0x40 : 0));
            c->pfr &= 0xC0;                             /* the flags clear as they're read */
            return v;
        }
    case R4:
        return rs ? c->page1[4] : c->ram[R4] & 0xBF;    /* (D6 reads 0) */
    case RAM0D:
        return c->ram[RAM0D] & 0x03;
    case 0x0F: case 0x10: case 0x11: case 0x12:
        return 0;
    case SAVE: case SAVE + 1: case SAVE + 2: case SAVE + 3: case SAVE + 4:
        if (c->ram[R4] & 0x80) {                        /* the time save RAM follows the clock */
            memcpy(&c->ram[SAVE], &c->ram[SEC], 5);
        }
        return c->ram[reg];
    default:
        return c->ram[reg];
    }
}

void dp8573_write(dp8573_t *c, int reg, uint8_t v, uint64_t now)
{
    reg &= 31;
    catch_up(c, now);
    bool rs = (c->ram[MSR] & 0x40) != 0;
    switch (reg) {
    case MSR:                                           /* D3, D2 cleared by a one; D7-D4 written */
        c->ram[MSR] = (uint8_t)((v & 0xF0) | (c->ram[MSR] & 0x0C & ~v));
        break;
    case R1:
        if (rs) {
            bool start = (v & RTMR_START) != 0;
            if (start && !c->running) {
                c->frac = 0;                            /* the prescaler starts from its beginning */
                c->osc_fail = false;
            }
            c->running = start;
            c->page1[1] = v;
        }
        break;
    case R2:
        if (rs) {
            c->page1[2] = v;
        }
        break;
    case R3:
        if (rs) {
            c->page1[3] = v;
        } else {
            c->pfr = (uint8_t)((c->pfr & 0x3F) | (v & 0x80));   /* D7 test mode; D6 the supply mode */
        }
        break;
    case R4:
        if (rs) {
            c->page1[4] = v;
        } else {
            if ((c->ram[R4] & 0x80) && !(v & 0x80)) {
                memcpy(&c->ram[SAVE], &c->ram[SEC], 5); /* 1 -> 0: the time frozen in the save RAM */
            }
            c->ram[R4] = v;
        }
        break;
    case 0x0F: case 0x10: case 0x11: case 0x12:
        break;
    default:
        c->ram[reg] = v;
        break;
    }
}
