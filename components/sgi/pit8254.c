/*
 * The Intel 8254 interval timer (pit8254.h), from Intel's data sheet: the
 * mode definitions and "Operation Common to All Modes" are what this
 * follows; a counter decrements and loads on its CLK's falling edges (a
 * pulse here), a count written is loaded on the next pulse.
 *
 * A counter that counts is a stretch (pit8254_seg_t): from the pulse that
 * loaded a count, its counting element and OUT at the k-th pulse after are
 * closed forms of k, and so are the number of OUT's edges up to there and
 * where the next one falls. Modes 2 and 3 take a count written while they
 * run at the end of the cycle (2) or the half-cycle (3): a second stretch
 * from there.
 */
#include "pit8254.h"

#define RW(c)       (((c)->cw >> 4) & 3)
#define BCD(c)      ((c)->cw & 1)

static inline int mode_of(uint8_t cw)
{
    int m = (cw >> 1) & 7;
    return m >= 6 ? m - 4 : m;                  /* (X10, X11: modes 2 and 3) */
}

static inline uint32_t max_of(const pit8254_counter_t *c)
{
    return BCD(c) ? 10000 : 65536;
}

static uint32_t from_bcd(uint16_t v)
{
    return (v >> 12 & 15) * 1000u + (v >> 8 & 15) * 100u + (v >> 4 & 15) * 10u + (v & 15);
}

static uint16_t to_bcd(uint32_t v)
{
    return (uint16_t)((v / 1000 % 10) << 12 | (v / 100 % 10) << 8 | (v / 10 % 10) << 4 | (v % 10));
}

/* a / b and a % b for b <= 65536 (the counts, the clock's period) by 32-bit
 * divisions: RV32 has no 64-bit one, and libgcc's took ~2% of the Tab5's
 * emulation with IRIX playing sound */
static inline uint64_t div_small(uint64_t a, uint32_t b, uint32_t *rem)
{
    uint32_t hi = (uint32_t)(a >> 32), lo = (uint32_t)a;
    if (!hi) {
        *rem = lo % b;
        return lo / b;
    }
    uint32_t qh = hi / b, r = hi % b;
    uint32_t m = r << 16 | lo >> 16, qm = m / b;    /* (r < b <= 2^16: no bits lost; qm, ql < 2^16) */
    r = m % b;
    uint32_t l = r << 16 | (lo & 0xFFFF), ql = l / b;
    *rem = l % b;
    return (uint64_t)qh << 32 | qm << 16 | ql;
}

static inline uint64_t udiv(uint64_t a, uint64_t b)
{
    uint32_t r;
    return b <= 65536 ? div_small(a, (uint32_t)b, &r) : a / b;
}

static inline uint64_t umod(uint64_t a, uint64_t b)
{
    uint32_t r;
    if (b <= 65536) {
        div_small(a, (uint32_t)b, &r);
        return r;
    }
    return a % b;
}

/* ---- A stretch: k = pulse - begin + k0 ---- */

static inline uint64_t seg_k(const pit8254_seg_t *s, uint64_t pulse)
{
    return pulse - s->begin + s->k0;
}

static inline uint32_t half(uint32_t n)        /* mode 3: the pulses OUT is high */
{
    return (n + 1) / 2;
}

static uint32_t seg_ce(const pit8254_seg_t *s, uint64_t k, uint32_t max)
{
    uint32_t n = s->n, v;
    switch (s->mode) {
    case 2:
        v = n - (uint32_t)umod(k, n);
        break;
    case 3: {
        uint32_t kk = (uint32_t)umod(k, n), hi = half(n);
        uint32_t from = (n & 1) ? n - 1 : n;    /* odd counts load N - 1 */
        v = kk < hi ? from - 2 * kk : from - 2 * (kk - hi);
        break;
    }
    default:                                    /* 0, 4: down from N, wrapping */
        v = (uint32_t)((n + max - (uint32_t)umod(k, max)) % max);
        break;
    }
    return v % max;
}

static bool seg_out(const pit8254_seg_t *s, uint64_t k)
{
    uint32_t n = s->n;
    switch (s->mode) {
    case 0: return k >= n;
    case 2: return n >= 2 && umod(k, n) != n - 1;    /* (a count of 1 is illegal: OUT stays low) */
    case 3: return n < 2 || umod(k, n) < half(n);
    case 4: return k != n;
    default: return true;
    }
}

/* Edges at positions 1..k (a transition between k - 1 and k) */
static uint64_t seg_edges(const pit8254_seg_t *s, uint64_t k, bool rise)
{
    uint64_t n = s->n;
    switch (s->mode) {
    case 0:
        return rise && k >= n;
    case 2:
        return n < 2 ? 0 : rise ? udiv(k, n) : udiv(k + 1, n);
    case 3:
        if (n < 2) {
            return 0;
        }
        return rise ? udiv(k, n) : k >= half(s->n) ? udiv(k - half(s->n), n) + 1 : 0;
    case 4:
        return rise ? k >= n + 1 : k >= n;
    default:
        return 0;
    }
}

/* The position after ka where the j-th edge (j >= 1) after it is */
static uint64_t seg_nth(const pit8254_seg_t *s, uint64_t ka, uint64_t j, bool rise)
{
    uint64_t n = s->n, target = seg_edges(s, ka, rise) + j;
    switch (s->mode) {
    case 0:
        return rise && target == 1 ? n : UINT64_MAX;
    case 2:
        return n < 2 ? UINT64_MAX : rise ? target * n : target * n - 1;
    case 3:
        return n < 2 ? UINT64_MAX : rise ? target * n : half(s->n) + (target - 1) * n;
    case 4:
        return target != 1 ? UINT64_MAX : rise ? n + 1 : n;
    default:
        return UINT64_MAX;
    }
}

/* ---- A counter at a pulse (no change to it) ---- */

static inline bool has_next(const pit8254_counter_t *c, uint64_t pulse)
{
    return c->pend && pulse >= c->next.begin;
}

static bool out_at(const pit8254_counter_t *c, uint64_t pulse)
{
    if (!c->run || pulse < c->seg.begin) {
        return c->level;
    }
    const pit8254_seg_t *s = has_next(c, pulse) ? &c->next : &c->seg;
    return seg_out(s, seg_k(s, pulse));
}

static uint32_t ce_at(const pit8254_counter_t *c, uint64_t pulse)
{
    if (!c->run || pulse < c->seg.begin) {
        return c->frozen;
    }
    const pit8254_seg_t *s = has_next(c, pulse) ? &c->next : &c->seg;
    return seg_ce(s, seg_k(s, pulse), max_of(c));
}

/* A stretch's edges from its begin up to `pulse`, the one into it from
 * `before` included
 */
static uint64_t stretch_edges(const pit8254_seg_t *s, bool before, uint64_t pulse, bool rise)
{
    bool first = seg_out(s, s->k0);
    uint64_t e = (before != first && first == rise) ? 1 : 0;
    return e + seg_edges(s, seg_k(s, pulse), rise) - seg_edges(s, s->k0, rise);
}

static uint64_t edges_at(const pit8254_counter_t *c, uint64_t pulse, bool rise)
{
    uint64_t e = rise ? c->rises : c->falls;
    if (!c->run || pulse < c->seg.begin) {
        return e;
    }
    if (!has_next(c, pulse)) {
        return e + stretch_edges(&c->seg, c->level, pulse, rise);
    }
    e += stretch_edges(&c->seg, c->level, c->next.begin - 1, rise);
    bool before = seg_out(&c->seg, seg_k(&c->seg, c->next.begin - 1));
    return e + stretch_edges(&c->next, before, pulse, rise);
}

/* The pulse after `pulse` where the j-th edge after it comes */
static uint64_t nth_edge(const pit8254_counter_t *c, uint64_t pulse, uint64_t j, bool rise)
{
    if (!c->run || j == 0) {
        return UINT64_MAX;
    }
    const pit8254_seg_t *s = &c->seg;
    bool before = c->level;
    for (int stretch = 0; stretch < 2; stretch++) {
        uint64_t end = (stretch == 0 && c->pend) ? c->next.begin - 1 : UINT64_MAX;
        if (pulse < s->begin) {                 /* its first pulse: the edge into it */
            bool first = seg_out(s, s->k0);
            if (before != first && first == rise && --j == 0) {
                return s->begin;
            }
            pulse = s->begin;
        }
        if (pulse <= end) {
            uint64_t ka = seg_k(s, pulse), avail = UINT64_MAX;
            if (end != UINT64_MAX) {
                avail = seg_edges(s, seg_k(s, end), rise) - seg_edges(s, ka, rise);
            }
            if (j <= avail) {
                uint64_t k = seg_nth(s, ka, j, rise);
                return k == UINT64_MAX ? UINT64_MAX : s->begin + (k - s->k0);
            }
            j -= avail;
        }
        if (stretch == 0 && c->pend) {
            before = seg_out(s, seg_k(s, c->next.begin - 1));
            pulse = c->next.begin - 1;
            s = &c->next;
        } else {
            break;
        }
    }
    return UINT64_MAX;
}

/* ---- Pulses and time ---- */

static uint64_t pulses(const pit8254_t *p, int i, uint64_t t)
{
    const pit8254_clock_t *k = &p->clock[i];
    if (k->src < 0) {
        return k->period ? udiv(t, k->period) : 0;
    }
    return edges_at(&p->c[k->src], pulses(p, k->src, t), false);
}

/* When counter i's pulse number q comes (after time t) */
static uint64_t pulse_time(const pit8254_t *p, int i, uint64_t q, uint64_t t)
{
    const pit8254_clock_t *k = &p->clock[i];
    if (q == UINT64_MAX) {
        return UINT64_MAX;
    }
    if (k->src < 0) {
        return q * k->period;
    }
    const pit8254_counter_t *s = &p->c[k->src];
    uint64_t now = pulses(p, k->src, t), have = edges_at(s, now, false);
    if (q <= have) {
        return t;
    }
    return pulse_time(p, k->src, nth_edge(s, now, q - have, false), t);
}

/* ---- Changes ---- */

/* A second stretch whose time has come becomes the first */
static void promote(pit8254_counter_t *c, uint64_t pulse)
{
    if (c->run && has_next(c, pulse)) {
        uint64_t last = c->next.begin - 1;
        c->falls += stretch_edges(&c->seg, c->level, last, false);
        c->rises += stretch_edges(&c->seg, c->level, last, true);
        c->level = seg_out(&c->seg, seg_k(&c->seg, last));
        c->seg = c->next;
        c->pend = false;
    }
}

/* Counting stops at `pulse`: the counting element and OUT kept */
static void stop(pit8254_counter_t *c, uint64_t pulse)
{
    promote(c, pulse);
    if (c->run && pulse >= c->seg.begin) {
        c->falls += stretch_edges(&c->seg, c->level, pulse, false);
        c->rises += stretch_edges(&c->seg, c->level, pulse, true);
        c->frozen = seg_ce(&c->seg, seg_k(&c->seg, pulse), max_of(c));
        c->level = seg_out(&c->seg, seg_k(&c->seg, pulse));
    }
    c->run = false;
    c->pend = false;
}

/* OUT set at a write (no pulse needed) */
static void set_level(pit8254_counter_t *c, bool level)
{
    if (c->level != level) {
        if (level) {
            c->rises++;
        } else {
            c->falls++;
        }
        c->level = level;
    }
}

static void latch_count(pit8254_counter_t *c, uint64_t pulse)
{
    if (!c->ol_valid) {
        uint32_t v = ce_at(c, pulse);
        c->ol = BCD(c) ? to_bcd(v) : (uint16_t)v;
        c->ol_valid = true;
        c->read_msb = false;
    }
}

static void latch_status(pit8254_counter_t *c, uint64_t pulse)
{
    if (!c->status_valid) {
        if (c->null_count && c->run && pulse >= (c->pend ? c->next.begin : c->seg.begin)) {
            c->null_count = false;              /* (the count was loaded since) */
        }
        c->status = (uint8_t)((out_at(c, pulse) ? 0x80 : 0) | (c->null_count ? 0x40 : 0) | c->cw);
        c->status_valid = true;
    }
}

/* A whole count written */
static void count_written(pit8254_counter_t *c, uint64_t pulse)
{
    uint32_t max = max_of(c);
    uint32_t n = BCD(c) ? from_bcd(c->cr) : c->cr;
    n = n == 0 || n > max ? max : n;
    int mode = mode_of(c->cw);
    c->null_count = true;
    promote(c, pulse);
    switch (mode) {
    case 0:
    case 4:
        stop(c, pulse);
        if (mode == 0) {
            set_level(c, false);
        }
        c->run = true;
        c->seg = (pit8254_seg_t){ .mode = (uint8_t)mode, .n = n, .begin = pulse + 1, .k0 = 0 };
        break;
    case 2:
    case 3:
        if (c->run && pulse < c->seg.begin) {   /* not loaded yet: this one instead */
            c->seg.n = n;
        } else if (c->run) {                    /* counting: from the end of the (half-)cycle */
            const pit8254_seg_t *s = &c->seg;
            uint64_t k = seg_k(s, pulse), cyc = k - umod(k, s->n), at;
            uint32_t k0 = 0;
            if (mode == 2) {
                at = cyc + s->n;
            } else if (umod(k, s->n) < half(s->n)) {
                at = cyc + half(s->n);          /* the low half next: the new count's low half */
                k0 = half(n);
            } else {
                at = cyc + s->n;
            }
            c->next = (pit8254_seg_t){ .mode = (uint8_t)mode, .n = n, .begin = s->begin + (at - s->k0), .k0 = k0 };
            c->pend = true;
        } else {
            c->run = true;
            c->seg = (pit8254_seg_t){ .mode = (uint8_t)mode, .n = n, .begin = pulse + 1, .k0 = 0 };
        }
        break;
    default:                                    /* 1, 5: wait for a trigger GATE never gives */
        stop(c, pulse);
        break;
    }
}

/* ---- The chip ---- */

void pit8254_init(pit8254_t *p, const pit8254_clock_t clock[3])
{
    for (int i = 0; i < 3; i++) {
        p->clock[i] = clock[i];
        /* power-on: "the mode, count and output are undefined"; here mode 0
           in two-byte format, stopped, OUT low */
        p->c[i] = (pit8254_counter_t){ .cw = 0x30, .cw_written = true, .level = false };
    }
}

uint8_t pit8254_read(pit8254_t *p, int port, uint64_t t)
{
    if (port == 3) {
        return 0xFF;                            /* (a no-operation: the bus floats) */
    }
    pit8254_counter_t *c = &p->c[port];
    uint64_t pulse = pulses(p, port, t);
    if (c->status_valid) {
        c->status_valid = false;
        return c->status;
    }
    uint16_t v;
    if (c->ol_valid) {
        v = c->ol;
    } else {
        uint32_t ce = ce_at(c, pulse);
        v = BCD(c) ? to_bcd(ce) : (uint16_t)ce;
    }
    switch (RW(c)) {
    case 1:
        c->ol_valid = false;
        return (uint8_t)v;
    case 2:
        c->ol_valid = false;
        return (uint8_t)(v >> 8);
    default:
        if (!c->read_msb) {
            c->read_msb = true;
            return (uint8_t)v;
        }
        c->read_msb = false;
        c->ol_valid = false;
        return (uint8_t)(v >> 8);
    }
}

void pit8254_write(pit8254_t *p, int port, uint8_t v, uint64_t t)
{
    if (port == 3) {
        int sc = v >> 6;
        if (sc == 3) {                          /* read-back: D5 0 count, D4 0 status, D3-D1 counters 2-0 */
            for (int i = 0; i < 3; i++) {
                if (v & (2 << i)) {
                    uint64_t pulse = pulses(p, i, t);
                    if (!(v & 0x20)) {
                        latch_count(&p->c[i], pulse);
                    }
                    if (!(v & 0x10)) {
                        latch_status(&p->c[i], pulse);
                    }
                }
            }
            return;
        }
        pit8254_counter_t *c = &p->c[sc];
        uint64_t pulse = pulses(p, sc, t);
        if (((v >> 4) & 3) == 0) {              /* the counter latch command */
            latch_count(c, pulse);
            return;
        }
        stop(c, pulse);                         /* a control word: the counter's logic reset */
        c->cw = v & 0x3F;
        c->cw_written = true;
        c->lsb_written = false;
        c->read_msb = false;
        c->ol_valid = false;
        c->status_valid = false;
        c->null_count = true;
        set_level(c, mode_of(c->cw) != 0);      /* mode 0: OUT low; the others high */
        return;
    }
    pit8254_counter_t *c = &p->c[port];
    uint64_t pulse = pulses(p, port, t);
    switch (RW(c)) {
    case 1:
        c->cr = v;
        count_written(c, pulse);
        break;
    case 2:
        c->cr = (uint16_t)(v << 8);
        count_written(c, pulse);
        break;
    default:
        if (!c->lsb_written) {
            c->cr_lsb = v;
            c->lsb_written = true;
            if (mode_of(c->cw) == 0) {          /* mode 0: the first byte stops counting, OUT low */
                stop(c, pulse);
                set_level(c, false);
            }
        } else {
            c->lsb_written = false;
            c->cr = (uint16_t)(c->cr_lsb | v << 8);
            count_written(c, pulse);
        }
        break;
    }
}

bool pit8254_out(const pit8254_t *p, int counter, uint64_t t)
{
    return out_at(&p->c[counter], pulses(p, counter, t));
}

uint64_t pit8254_rises(const pit8254_t *p, int counter, uint64_t t)
{
    return edges_at(&p->c[counter], pulses(p, counter, t), true);
}

uint64_t pit8254_next_rise(const pit8254_t *p, int counter, uint64_t t)
{
    uint64_t now = pulses(p, counter, t);
    uint64_t q = nth_edge(&p->c[counter], now, 1, true);
    if (q == UINT64_MAX) {
        return UINT64_MAX;
    }
    uint64_t at = pulse_time(p, counter, q, t);
    return at > t ? at : t + 1;
}
