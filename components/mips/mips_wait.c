/*
 * The wait-loop skip (mips.h's mips_wait_t). Every MIPS_WAIT_EVERY
 * instructions mips_run() asks; while the CPU stays near the same PC, the
 * loop around it is found (a branch back to at or before the PC within
 * MIPS_WAIT_MAX instructions) and kept with its words. A pass is worked out
 * from the registers and memory as they are, without side effects
 * (mips_peek_load(): D-cache hits, or plain memory uncached): ALU
 * instructions, loads, branches and J inside the loop, nothing else. If the
 * loop comes back to its start with the registers it started with (or one
 * pass later: then the CPU is set to that pass's state at the start), it
 * would spin the same until something outside the CPU changes: an
 * interrupt or memory written by a device, which happen between slices. So
 * the clock goes to the slice's end.
 *
 * A countdown (a branch to itself on rX with `addiu rX, rX, -1` in its delay
 * slot: the PROM's delay loops, a third of its instructions while the chime
 * plays) runs one turn the CPU's way for its clocks, then passes as many
 * whole turns as fit before the slice's end, the last one left to run (the
 * loop's own way out); no memory, nothing but the register and the time.
 *
 * A pass writes a load's register at once, so an instruction reading it in
 * the load's delay slot (what the pipeline would give the old value) isn't
 * a pass's (compilers don't emit that). Not checked: a loop that is in a
 * branch's delay slot or has a load in flight, interrupts deliverable, the
 * caches isolated or swapped.
 */
#include <string.h>
#include "mips_internal.h"

#define OP(i)       ((i) >> 26)
#define RS(i)       (((i) >> 21) & 31)
#define RT(i)       (((i) >> 16) & 31)
#define RD(i)       (((i) >> 11) & 31)
#define SA(i)       (((i) >> 6) & 31)
#define FN(i)       ((i) & 63)
#define SIMM(i)     ((uint32_t)(int32_t)(int16_t)(i))
#define UIMM(i)     ((i) & 0xFFFFu)

typedef struct {
    uint32_t r[32], hi, lo;
} wregs_t;

enum { PASS_OK, PASS_NO };

/* A branch or J at pc and its target */
static bool branch_target(uint32_t w, uint32_t pc, uint32_t *target)
{
    switch (OP(w)) {
    case 0x01: case 0x04: case 0x05: case 0x06: case 0x07:
        *target = pc + 4 + (SIMM(w) << 2);
        return true;
    case 0x02:
        *target = ((pc + 4) & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2);
        return true;
    default:
        return 0;
    }
}

/* From `from` round to the loop's start, at most 2 x MIPS_WAIT_MAX
 * instructions; the instructions in *n */
static int pass(const mips_t *m, const mips_wait_t *W, wregs_t *s, uint32_t from, unsigned *n)
{
    uint32_t pc = from, npc = from + 4, loaded = 0;
    bool slot = false;
    for (unsigned k = 0; k < 2 * MIPS_WAIT_MAX; k++) {
        if (pc < W->start || pc >= W->end) {
            return PASS_NO;                             /* (it leaves the loop) */
        }
        uint32_t w = W->words[(pc - W->start) >> 2];
        uint32_t rs = RS(w), rt = RT(w), a = s->r[rs], b = s->r[rt];
        uint32_t next = npc + 4, reads = 0, ld = 0, v = 0;
        int wr = 0;
        bool branch = false;
        switch (OP(w)) {
        case 0x00:
            reads = 1u << rs | 1u << rt;
            wr = (int)RD(w);
            switch (FN(w)) {
            case 0x00: v = b << SA(w); reads = 1u << rt; break;                         /* SLL (NOP) */
            case 0x02: v = b >> SA(w); reads = 1u << rt; break;                         /* SRL */
            case 0x03: v = (uint32_t)((int32_t)b >> SA(w)); reads = 1u << rt; break;    /* SRA */
            case 0x04: v = b << (a & 31); break;                                        /* SLLV */
            case 0x06: v = b >> (a & 31); break;                                        /* SRLV */
            case 0x07: v = (uint32_t)((int32_t)b >> (a & 31)); break;                   /* SRAV */
            case 0x10: v = s->hi; reads = 0; break;                                     /* MFHI */
            case 0x12: v = s->lo; reads = 0; break;                                     /* MFLO */
            case 0x21: v = a + b; break;                                                /* ADDU */
            case 0x23: v = a - b; break;                                                /* SUBU */
            case 0x24: v = a & b; break;                                                /* AND */
            case 0x25: v = a | b; break;                                                /* OR */
            case 0x26: v = a ^ b; break;                                                /* XOR */
            case 0x27: v = ~(a | b); break;                                             /* NOR */
            case 0x2A: v = (int32_t)a < (int32_t)b; break;                              /* SLT */
            case 0x2B: v = a < b; break;                                                /* SLTU */
            default: return PASS_NO;
            }
            break;
        case 0x01: {                                    /* REGIMM (as mips.c has it) */
            bool taken = (rt & 1) ? (int32_t)a >= 0 : (int32_t)a < 0;
            reads = 1u << rs;
            branch = true;
            if (taken) {
                next = pc + 4 + (SIMM(w) << 2);
            }
            if ((rt & 0x1E) == 0x10) {
                wr = 31;
                v = pc + 8;
            }
            break;
        }
        case 0x02:                                      /* J */
            branch = true;
            next = ((pc + 4) & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2);
            break;
        case 0x04: case 0x05: case 0x06: case 0x07: {   /* BEQ, BNE, BLEZ, BGTZ */
            bool taken = OP(w) == 0x04 ? a == b : OP(w) == 0x05 ? a != b : OP(w) == 0x06 ? (int32_t)a <= 0
                                                                                        : (int32_t)a > 0;
            reads = OP(w) <= 0x05 ? (1u << rs | 1u << rt) : 1u << rs;
            branch = true;
            if (taken) {
                next = pc + 4 + (SIMM(w) << 2);
            }
            break;
        }
        case 0x09: wr = (int)rt; v = a + SIMM(w); reads = 1u << rs; break;                      /* ADDIU */
        case 0x0A: wr = (int)rt; v = (int32_t)a < (int32_t)SIMM(w); reads = 1u << rs; break;    /* SLTI */
        case 0x0B: wr = (int)rt; v = a < SIMM(w); reads = 1u << rs; break;                      /* SLTIU */
        case 0x0C: wr = (int)rt; v = a & UIMM(w); reads = 1u << rs; break;                      /* ANDI */
        case 0x0D: wr = (int)rt; v = a | UIMM(w); reads = 1u << rs; break;                      /* ORI */
        case 0x0E: wr = (int)rt; v = a ^ UIMM(w); reads = 1u << rs; break;                      /* XORI */
        case 0x0F: wr = (int)rt; v = UIMM(w) << 16; break;                                      /* LUI */
        case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: {    /* LB, LH, LW, LBU, LHU */
            int size = OP(w) == 0x23 ? 4 : (OP(w) & 1) ? 2 : 1;
            if (!mips_peek_load(m, a + SIMM(w), size, &v)) {
                return PASS_NO;
            }
            if (OP(w) == 0x20) {
                v = (uint32_t)(int32_t)(int8_t)v;
            } else if (OP(w) == 0x21) {
                v = (uint32_t)(int32_t)(int16_t)v;
            }
            reads = 1u << rs;
            wr = (int)rt;
            ld = rt;
            break;
        }
        default:
            return PASS_NO;
        }
        if ((loaded && (reads & (1u << loaded))) || (slot && branch)) {
            return PASS_NO;
        }
        if (wr) {
            s->r[wr] = v;
        }
        loaded = ld;
        pc = npc;
        npc = next;
        slot = branch;
        if (pc == W->start && !slot) {
            *n = k + 1;
            return loaded ? PASS_NO : PASS_OK;          /* (a load's value in flight round the jump: no) */
        }
    }
    return PASS_NO;
}

/* The instructions as mips_peek_insn() reads them, for one check: the TLB
 * and the status don't change inside it, so a page is translated once, not
 * every word (a check that finds no loop reads 32), and a page of the bus's
 * RAM (its `ram` units, the memory its peek reads) is read straight, the
 * rest through the peek. The same words, so the same decisions (2026-12-09:
 * on the Tab5 these reads were most of the check's ~6-9% of core 1 while
 * IRIX booted, ~70 instructions a word through three calls) */
typedef struct {
    uint32_t vpage, ppage;                              /* the page translated (vpage 1: none yet) */
    const uint8_t *ram;                                 /* its bytes in the bus's RAM (NULL: through the peek) */
    bool ok, cached;
} reader_t;

static void read_page(const mips_t *m, reader_t *rd, uint32_t vpage)
{
    const mips_bus_t *b = &m->bus;
    uint32_t pa = 0;
    rd->vpage = vpage;
    rd->ok = b->peek && mips_peek_translate(m, vpage, &pa, &rd->cached);
    rd->ppage = pa & ~0xFFFu;
    rd->ram = NULL;
    if (rd->ok && b->ram && b->ram_shift >= 12 && b->ram_shift < 32 && (pa >> b->ram_shift) < b->ram_units &&
        b->ram[pa >> b->ram_shift]) {
        rd->ram = b->ram[pa >> b->ram_shift] + (rd->ppage & ((1u << b->ram_shift) - 1));
    }
}

static inline __attribute__((always_inline)) bool read_insn(const mips_t *m, reader_t *rd, uint32_t va, uint32_t *insn,
                                                             uint32_t *pa_out)
{
    if (va & 3) {
        return false;
    }
    if ((va & ~0xFFFu) != rd->vpage) {
        read_page(m, rd, va & ~0xFFFu);
    }
    if (!rd->ok) {
        return false;
    }
    uint32_t off = va & 0xFFFu, pa = rd->ppage | off;
    if (pa_out) {
        *pa_out = pa;
    }
    const mips_cache_t *c = m->icur;
    if (rd->cached && c->w) {
        uint32_t i = (pa >> 2) & c->mask;
        if (c->w[i].tag == (pa | 1)) {
            *insn = c->w[i].data;                       /* (what the CPU runs) */
            return true;
        }
    }
    if (rd->ram) {
        const uint8_t *p = rd->ram + off;
        *insn = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        return true;
    }
    return m->bus.peek(m->bus.ctx, pa, insn) == 0;
}

/* The loop around pc: a branch back to at or before pc within
 * MIPS_WAIT_MAX instructions from it */
static bool find(const mips_t *m, reader_t *rd, mips_wait_t *W, uint32_t pc)
{
    W->end = 0;
    for (unsigned k = 0; k < MIPS_WAIT_MAX; k++) {
        uint32_t at = pc + 4 * k, w, target;
        if (!read_insn(m, rd, at, &w, NULL)) {
            return 0;
        }
        if (branch_target(w, at, &target) && target <= pc && at + 8 - target <= 4u * MIPS_WAIT_MAX) {
            uint32_t pa = 0;
            for (uint32_t x = target; x < at + 8; x += 4) {
                if (!read_insn(m, rd, x, &W->words[(x - target) >> 2], x == target ? &pa : NULL)) {
                    return 0;
                }
            }
            W->start = target;
            W->end = at + 8;
            W->pa = pa;
            W->dead = false;
            return true;
        }
    }
    return 0;
}

/* The kept loop's code is still there (the same physical page, the same
 * words) */
static bool same_code(const mips_t *m, reader_t *rd, const mips_wait_t *W)
{
    for (uint32_t x = W->start; x < W->end; x += 4) {
        uint32_t w, pa;
        if (!read_insn(m, rd, x, &w, x == W->start ? &pa : NULL) || w != W->words[(x - W->start) >> 2] ||
            (x == W->start && pa != W->pa)) {
            return 0;
        }
    }
    return 1;
}

/* A check found no wait (no loop, a pass that isn't one, a loop that
 * counts): none in that 128-byte stretch of code for a while, twice as long
 * each time one finds none there again, until one skips. Code that runs in
 * short chains (the PROM's uncached loops: 64 clocks are ~5 instructions)
 * was otherwise checked after nearly every chain, for nothing: half the
 * Tab5's time in the PROM (2026-12-08). A wait loop there passes at most
 * that long without its skip; one elsewhere is found as before. */
static inline uint32_t stretch(uint32_t pc)
{
    return (pc >> 7) + 1;
}

static inline unsigned slot(uint32_t tag)
{
    return (tag ^ (tag >> 5) ^ (tag >> 10)) % MIPS_WAIT_QUIETS;
}

static int quiet(mips_t *m, mips_wait_t *W, int why)
{
    W->no[why]++;
    uint32_t tag = stretch(m->pc);
    __typeof__(W->quiet[0]) *q = &W->quiet[slot(tag)];
    if (q->tag != tag || !q->len) {
        q->tag = tag;
        q->len = MIPS_WAIT_QUIET_MIN;
    } else if (q->len < MIPS_WAIT_QUIET_MAX) {
        q->len *= 2;
    }
    q->until = m->clk + q->len;
    return 0;
}

/* The kept loop is a countdown: its register (0: not one) */
static unsigned countdown_reg(const mips_wait_t *W)
{
    if (W->end - W->start != 8) {
        return 0;
    }
    uint32_t b = W->words[0], a = W->words[1];
    unsigned r = RS(b);
    if (!((OP(b) == 0x07 || OP(b) == 0x05) && RT(b) == 0 && UIMM(b) == 0xFFFFu)) {
        return 0;                                       /* (bgtz rX, . / bne rX, zero, .) */
    }
    if (OP(a) != 0x09 || RS(a) != r || RT(a) != r || UIMM(a) != 0xFFFFu) {
        return 0;                                       /* (addiu rX, rX, -1) */
    }
    return r;
}

/* At its start: a turn the CPU's way, then the turns that fit in the slice
 * (the last one left: the loop leaves by itself) */
static int countdown(mips_t *m, mips_wait_t *W, unsigned r)
{
    uint32_t v = m->r[r];
    uint64_t turns = OP(W->words[0]) == 0x07 ? ((int32_t)v > 0 ? (uint64_t)v + 1 : 1) : (uint64_t)v + 1;
    if (turns < 3) {
        return 0;
    }
    uint64_t c0 = m->clk, i0 = m->insns;
    mips_step(m);
    mips_step(m);
    if (m->pc != W->start || m->delay || m->ld_reg || m->r[r] != v - 1 || m->clk <= c0 || m->insns != i0 + 2) {
        return 0;                                       /* (something else happened: as it is) */
    }
    uint64_t dc = m->clk - c0, k = turns - 2;           /* (one run, the last left) */
    uint64_t fit = m->until > m->clk ? (m->until - m->clk) / dc : 0;
    k = k < fit ? k : fit;
    m->r[r] -= (uint32_t)k;
    m->clk += k * dc;
    m->insns += 2 * k;
    W->countdowns++;
    W->turns += k;
    return 1;
}

bool mips_wait_quiet(const mips_t *m, uint32_t pc)
{
    uint32_t tag = stretch(pc);
    return m->wait.quiet[slot(tag)].tag == tag && m->clk < m->wait.quiet[slot(tag)].until;
}

int mips_wait_check(mips_t *m)
{
    mips_wait_t *W = &m->wait;
    uint32_t pc = m->pc, near = W->near;
    W->near = pc;
    if (pc - near + 4u * MIPS_WAIT_MAX > 8u * MIPS_WAIT_MAX) {
        W->no[MIPS_WAIT_NO_MOVED]++;
        return 0;
    }
    uint32_t tag = stretch(pc);
    if (W->quiet[slot(tag)].tag == tag && m->clk < W->quiet[slot(tag)].until) {
        W->no[MIPS_WAIT_NO_QUIET]++;
        return 0;
    }
    if (m->delay || m->ld_reg) {
        /* (between instructions that are: the next instruction asks again,
           else a check every MIPS_WAIT_EVERY would meet the same place in an
           8-instruction loop every time) */
        W->no[MIPS_WAIT_NO_STATE]++;
        W->near = near;
        return -1;
    }
    if ((m->status & (MIPS_SR_ISC | MIPS_SR_SWC)) ||
        ((m->status & MIPS_SR_IEC) && (((m->cause & 0x300u) | mips_ip_lines(m)) & m->status & MIPS_SR_IM))) {
        W->no[MIPS_WAIT_NO_STATE]++;
        return 0;
    }
    reader_t rd = { .vpage = 1 };
    if (!W->end || pc < W->start || pc >= W->end || (!W->dead && !same_code(m, &rd, W))) {
        if (!find(m, &rd, W, pc)) {
            return quiet(m, W, MIPS_WAIT_NO_FIND);
        }
    }
    unsigned cr = countdown_reg(W);
    if (cr && pc == W->start) {
        return countdown(m, W, cr);
    }
    if (W->dead) {
        return quiet(m, W, MIPS_WAIT_NO_COUNTS);
    }
    wregs_t s1, s2, s3;
    memcpy(s1.r, m->r, sizeof(s1.r));
    s1.hi = m->hi;
    s1.lo = m->lo;
    unsigned n1 = 0, n2 = 0, n3 = 0;
    s2 = s1;
    if ((pc != W->start && pass(m, W, &s1, pc, &n1) != PASS_OK) ||
        ((s2 = s1), pass(m, W, &s2, W->start, &n2) != PASS_OK)) {
        return quiet(m, W, MIPS_WAIT_NO_PASS);
    }
    if (memcmp(&s1, &s2, sizeof(s1))) {
        s3 = s2;
        if (pass(m, W, &s3, W->start, &n3) != PASS_OK) {
            return quiet(m, W, MIPS_WAIT_NO_PASS);
        }
        if (memcmp(&s2, &s3, sizeof(s2))) {
            W->dead = true;                             /* (it counts: a delay loop, not a wait) */
            return quiet(m, W, MIPS_WAIT_NO_COUNTS);
        }
        s1 = s2;                                        /* (the fixed point a pass later) */
        n1 += n2;
    }
    memcpy(m->r, s1.r, sizeof(m->r));
    m->r[0] = 0;
    m->hi = s1.hi;
    m->lo = s1.lo;
    m->pc = W->start;
    m->npc = W->start + 4;
    m->insns += n1;
    m->clk += n1;
    if (m->clk < m->until) {
        W->clocks += m->until - m->clk;
        m->clk = m->until;
    }
    W->skips++;
    W->quiet[slot(tag)].len = 0;
    return 1;
}
