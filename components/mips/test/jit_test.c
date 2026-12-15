/*
 * The translating core against the interpreter (docs/jit-design-2026-12-06.md):
 * random programs of the instructions it translates and their neighbours,
 * each run by the interpreter and then, from the same state, with every
 * block translated at once (through rvsim.c, the code the Tab5 runs); the
 * registers, HI/LO, the PC, the clock, the instructions counted, CP0,
 * memory, the D-cache and the devices' accesses compared.
 *
 *   jit_test [cases] [seed]        JIT_TEST_SHOW=<case>: that case's program;
 *                                  JIT_TEST_ARENA_KB=<n> the code's room (1024:
 *                                  every call near; 8192: the blocks past a
 *                                  jal's reach from the routines, the far forms)
 *
 * A program: a body of random instructions (forward branches and jumps
 * only, delay slots of any kind, loads and stores through kseg0, kseg1, a
 * TLB page that's valid, one that's read only and one that's invalid, a
 * device that counts its reads, misaligned at times; ADD/SUB that overflow,
 * MULT/DIV and HI/LO, LWL/LWR, a load whose next instruction reads it,
 * instructions left to the interpreter; JR/JALR through the indirect
 * jumps' table: to the loop's end, to its kseg0/kseg1 alias, to kseg0 from
 * user mode (an address error though the table has the target from the
 * handler's own JR), a loop of one block through its JR alone, and in some
 * user programs calls of a landing page mapped by ASID (0's and 5's, or
 * 5's invalid) after an ASID's change, by JALR or JAL (another kuseg
 * page's block linked through a stub), its page looked up by loads too:
 * each check of the table's and the stubs' routines planted away, a case
 * fails), run three
 * times (a loop at its end), then a store to the device's stop address and
 * a SYSCALL: the
 * block ends after the store, so both runs stop at the same instruction.
 * The translated run goes in slices of 50-300 clocks, none to overrun its
 * end by more than a block (linked blocks go back to the dispatcher).
 * Exceptions go to a handler that returns past the instruction (past the
 * branch in a delay slot); interrupts (the programs' own: Cause's IP0) to
 * EPC with IP0 cleared, each one's EPC added into a word of memory (where
 * it was taken shows). Kernel programs open interrupt windows: IM0 and
 * IEc on by MTC0 to Status or Cause in a block, MTC0 to Status or RFE (IEp
 * on) in a JR's slot, IP0 pending half the time; TLBR at times makes ASID
 * 5's entry EntryHi's; loads or stores through one register around an
 * ASID's change, the page ASID 5's uncached elsewhere (after an LWL put
 * that mapping in the TLB's recent lookups); a loop of stores and a load
 * with the caches isolated in odd passes or in even ones (blocks of both
 * kinds at the same code). The I-cache holds the program beforehand: the
 * interpreter's clock is then the translator's rule (every cached fetch a
 * hit); code in kseg1 a quarter of the time (uncached fetches' waits).
 *
 * The second half of the cases: a CPU without an I-cache (every fetch from
 * memory, so no stale code and the same fetch costs on both sides), whose
 * programs also overwrite instructions behind them with other ALU
 * instructions: the blocks there must be dropped and translated again when
 * the next pass comes round; in those across two pages, a J from the first
 * with a load in its slot to the second, whose target is later overwritten
 * with an instruction reading the load's register (a stub's load in flight
 * must stay so when its target was dropped).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mips.h"
#include "../mips_jit.h"

#define RAM_SIZE    (1u << 20)
#define DEV_BASE    0x1F000000u
#define DEV_STOP    0x1F000100u
static uint32_t CODE_PA;                /* 0x11000, or 0x11F00 (across a page); not on the vectors' lines in the
                                           32 KB I-cache */
#define DATA_PA     0x40000u
#define DATA_SIZE   0x10000u
#define WAIT_RAM    2
#define WAIT_DEV    5

static struct {
    mips_t cpu;
    uint8_t ram[RAM_SIZE];
    uint32_t dev_count, dev_hash;
    uint32_t last;                      /* the memory bus's last word (as the IP12's) */
} s;
static uint8_t *s_units[RAM_SIZE >> 12];  /* the bus's RAM for the translator's stores: 4 KB units */

static uint32_t cache_mem[2 * 2 * 8192];

static int bus_read(void *ctx, uint32_t pa, int size, uint32_t *v)
{
    (void)ctx;
    if (pa < RAM_SIZE) {
        s.cpu.clk += WAIT_RAM;
        uint32_t x = 0;
        for (int i = 0; i < size; i++) {
            x = x << 8 | s.ram[pa + (uint32_t)i];
        }
        *v = x;
        return 0;
    }
    if (pa >= DEV_BASE && pa < DEV_BASE + 0x1000) {
        s.cpu.clk += WAIT_DEV;
        *v = (s.dev_count++ * 0x01010101u ^ pa) & (size == 4 ? 0xFFFFFFFFu : size == 2 ? 0xFFFFu : 0xFFu);
        s.dev_hash = (s.dev_hash ^ pa ^ (uint32_t)size << 28) * 16777619u;
        return 0;
    }
    return 1;
}

static int bus_fetch(void *ctx, uint32_t pa, uint32_t *insn)
{
    return bus_read(ctx, pa, 4, insn);
}

static void bus_write(void *ctx, uint32_t pa, int size, uint32_t v)
{
    (void)ctx;
    if (pa < RAM_SIZE) {
        /* (no wait states, the bytes and the bus's last word: what mips.h
           asks of the bus's RAM) */
        int sh = 8 * (4 - (int)(pa & 3) - size);
        sh = sh > 0 ? sh : 0;
        uint32_t mask = (size == 4 ? 0xFFFFFFFFu : (1u << (8 * size)) - 1) << sh;
        s.last = (s.last & ~mask) | ((v << sh) & mask);
        for (int i = size - 1; i >= 0; i--) {
            s.ram[pa + (uint32_t)i] = (uint8_t)v;
            v >>= 8;
        }
        return;
    }
    if (pa >= DEV_BASE && pa < DEV_BASE + 0x1000) {
        s.cpu.clk += WAIT_DEV;
        s.dev_hash = (s.dev_hash ^ pa ^ v ^ (uint32_t)size << 28 ^ 0x80000000u) * 16777619u;
        if (pa == DEV_STOP) {
            mips_end_run(&s.cpu);
        }
    }
}

static int bus_peek(void *ctx, uint32_t pa, uint32_t *word)
{
    (void)ctx;
    if (pa + 4 > RAM_SIZE) {
        return 1;
    }
    pa &= ~3u;
    *word = (uint32_t)s.ram[pa] << 24 | (uint32_t)s.ram[pa + 1] << 16 | (uint32_t)s.ram[pa + 2] << 8 | s.ram[pa + 3];
    return 0;
}

/* ---- Random programs ---- */

static uint64_t s_rng;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 7;
    s_rng ^= s_rng << 17;
    return (uint32_t)(s_rng >> 16);
}

static uint32_t below(uint32_t n)
{
    return rnd() % n;
}

static uint32_t enc_r(uint32_t rs, uint32_t rt, uint32_t rd, uint32_t sa, uint32_t fn)
{
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn;
}

static uint32_t enc_i(uint32_t op, uint32_t rs, uint32_t rt, uint32_t imm)
{
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF);
}

/* registers: 1-15 for anything, 16-21 bases (16 kseg0 data, 17 kseg1 data,
   18 a TLB page, 19 a jump target, 20 the loop's count, 21 the device),
   22-25 and 28-31 sources, 26-27 the handler's */
static uint32_t dst(void) { return 1 + below(15); }
static uint32_t src(void)
{
    static const uint8_t pick[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 22, 23, 24, 25, 28, 30, 31 };
    return pick[below(sizeof(pick))];
}
static uint32_t base(void)
{
    static const uint8_t pick[] = { 16, 16, 16, 17, 17, 18, 18, 21, 24, 24, 29 };
    return pick[below(sizeof(pick))];
}

#define BODY    96
static uint32_t s_prog[BODY + 16];
static int s_nprog;
static bool s_noicache;                                 /* (the second half: stores into the code) */
static bool s_spin;                                     /* (a quarter: a tight loop of 2000 passes first) */
static int s_spin_jr;                                   /* (... a third of them through a JR and a link, a third
                                                           through a JR alone: chains through the indirect jumps'
                                                           table, which must stop at a slice's end) */
static bool s_user;                                     /* (a quarter: the program in user mode, at a kuseg page) */
static bool s_alt;                                      /* (half of those: JALR r31 to a landing page instead of JR
                                                           to the loop's end, after an ASID's change: ASID 0's page
                                                           returns (jr r31), ASID 5's too but counts in gp, or
                                                           (s_alt_inv) is ASID 0's page invalid; r24's loads look the
                                                           page up in the ASID then; no TLB writes, no jr r30) */
static bool s_alt_inv;
#define LAND_VA     (USER_VA + 0x2080u)                 /* the landing's word (r19 then) */
#define LAND0_PA    0x15080u                            /* ASID 0's, ASID 5's (not on the program's I-cache lines) */
#define LAND5_PA    0x16080u
#define HOP_VA      0x80000090u                         /* the handler's body, reached by a JR (r30 in user mode) */
#define USER_VA     0x00180000u                         /* a user program's pages (not on the data pages' slots in
                                                           the TLB's recent lookups: a JR's table looks there) */
static uint32_t s_code_va;                              /* the program's first instruction */

static uint32_t mem_offset(int size)
{
    int32_t off = (int32_t)below(0x200) - 0x100;
    if (below(10)) {
        off &= ~(size - 1);                             /* (aligned nine times in ten) */
    }
    return (uint32_t)off;
}

/* One instruction, not a branch (a delay slot's or the body's) */
static uint32_t plain(int k)
{
    (void)k;
    uint32_t r = below(100);
    if (r < 40) {                                       /* ALU */
        static const uint8_t fns[] = { 0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B };
        if (below(2)) {
            uint32_t fn = fns[below(sizeof(fns))];
            return enc_r(src(), src(), below(8) ? dst() : 0, below(32), fn);
        }
        static const uint8_t ops[] = { 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F };
        uint32_t imm = below(4) ? below(0x10000) : below(2) ? below(64) : 0xFFFF - below(64);
        return enc_i(ops[below(sizeof(ops))], src(), below(8) ? dst() : 0, imm);
    }
    if (r < 58) {                                       /* loads */
        static const uint8_t ops[] = { 0x20, 0x21, 0x23, 0x23, 0x24, 0x25, 0x22, 0x26 };
        uint32_t op = ops[below(sizeof(ops))];
        int size = op == 0x23 ? 4 : (op == 0x21 || op == 0x25) ? 2 : 1;
        return enc_i(op, base(), below(10) ? dst() : 0, mem_offset(size));
    }
    if (r < 70) {                                       /* stores */
        static const uint8_t ops[] = { 0x28, 0x29, 0x2B, 0x2B, 0x2A, 0x2E };
        uint32_t op = ops[below(sizeof(ops))];
        int size = op == 0x2B ? 4 : op == 0x29 ? 2 : 1;
        uint32_t b = base();
        return enc_i(op, b == 21 ? 16 : b, src(), mem_offset(size));    /* (stores not to the device's stop) */
    }
    if (r < 78) {                                       /* MULT/DIV and HI/LO */
        static const uint8_t fns[] = { 0x18, 0x19, 0x1A, 0x1B, 0x10, 0x12, 0x10, 0x12, 0x11, 0x13 };
        uint32_t fn = fns[below(sizeof(fns))];
        return enc_r(src(), src(), (fn == 0x10 || fn == 0x12) ? dst() : 0, 0, fn);
    }
    if (r < 86) {                                       /* ADD, SUB, ADDI: overflow */
        uint32_t x = below(3);
        if (x == 2) {
            return enc_i(0x08, src(), dst(), below(0x10000));
        }
        return enc_r(src(), src(), dst(), 0, x ? 0x22 : 0x20);
    }
    if (r < 92) {                                       /* left to the interpreter, and COP0 (translated in kernel code) */
        static const uint8_t mfc0s[] = { 0, 1, 2, 4, 8, 10, 12, 13, 14, 15 };
        static const uint8_t ops[] = { 0x01, 0x08 };   /* TLBR TLBP (TLBWR, TLBWI, Status: whole sequences) */
        switch (below(10)) {
        case 0: return 0x0000000Cu;                     /* SYSCALL */
        case 1: return 0x0000000Du;                     /* BREAK */
        case 2: return 0x40006000u | dst() << 16;       /* MFC0 rt, Status */
        case 3: return 0x44000000u | dst() << 16;       /* MFC1: no CU1, CpU */
        case 4: return 0x40805000u | 28u << 16;         /* MTC0 gp, EntryHi: ASID 5 */
        case 5: return 0x40805000u;                     /* MTC0 zero, EntryHi: ASID 0 */
        case 6: return 0x40000000u | dst() << 16 | (uint32_t)mfc0s[below(sizeof(mfc0s))] << 11;   /* MFC0 rt, any */
        case 7: return 0x40800000u | src() << 16 | (below(2) ? 2u : 4u) << 11;    /* MTC0 rt, EntryLo / Context */
        default: return 0x42000000u | ops[below(sizeof(ops))];
        }
    }
    return 0;                                           /* NOP */
}

/* The program's stop (its last word: the store's next), in either alias of
   kernel code (jr r30 goes on in the other) */
static bool at_stop(uint32_t pc)
{
    uint32_t stop = s_code_va + 4u * (uint32_t)(s_nprog - 1);
    return pc == stop || (!s_user && (pc ^ stop) == 0x20000000u);
}

static bool s_seq_inside[BODY + 16];                    /* (a sequence's words after its first) */
static bool s_seq_word[BODY + 16];                      /* (... and its first: no store overwrites them) */
static uint32_t s_ow;                                   /* (r23's word, an ADDIU the overwrites write) */

static void make_program(void)
{
    int n = 0, cross_t = 0;
    bool crossed = false, asid_seq = false;
    memset(s_seq_inside, 0, sizeof(s_seq_inside));
    memset(s_seq_word, 0, sizeof(s_seq_word));
    if (s_spin && s_spin_jr == 2) {                     /* addiu r25, r25, -1; slti r1, r25, 1; sll r1, r1, 5;
                                                           addu r1, r1, r22; jr r1; nop: one block, its JR to its
                                                           own start until r25 is 0 (then 8 words on; the
                                                           loop's later passes at once: signed) */
        s_prog[n++] = enc_i(0x09, 25, 25, 0xFFFF);
        s_prog[n++] = enc_i(0x0A, 25, 1, 1);
        s_prog[n++] = enc_r(0, 1, 1, 5, 0x00);
        s_prog[n++] = enc_r(1, 22, 1, 0, 0x21);
        s_prog[n++] = enc_r(1, 0, 0, 0, 0x08);
        s_prog[n++] = 0;
        s_prog[n++] = 0;
        s_prog[n++] = 0;
        for (int q = 0; q < n; q++) {
            s_seq_word[q] = true;
        }
    } else if (s_spin && s_spin_jr) {                   /* addiu r25, r25, -1; blez r25, out; nop; jr r22 (the
                                                           start); nop: two blocks, a link and the JR's table */
        s_prog[n++] = enc_i(0x09, 25, 25, 0xFFFF);
        s_prog[n++] = enc_i(0x06, 25, 0, 3);
        s_prog[n++] = 0;
        s_prog[n++] = enc_r(22, 0, 0, 0, 0x08);
        s_prog[n++] = 0;
        for (int q = 0; q < n; q++) {
            s_seq_word[q] = true;                       /* (not overwritten: a loop without its exit) */
        }
    } else if (s_spin) {                                /* addiu r25, r25, -1; bgtz r25, .-4; nop: a chain to itself */
        s_prog[n++] = enc_i(0x09, 25, 25, 0xFFFF);
        s_prog[n++] = enc_i(0x07, 25, 0, 0xFFFE);
        s_prog[n++] = 0;
    }
    while (n < BODY) {
        uint32_t r = below(100);
        int left = BODY - n;
        uint32_t ow_rs = (s_ow >> 21) & 31;
        if (s_noicache && (s_code_va & 0xFFFu) == 0xF00u && !crossed && n >= 50 && n <= 60 && ow_rs >= 1 &&
            ow_rs <= 15) {                              /* a J across the page's end, a load in its slot: its target
                                                           later overwritten with r23's word, which reads the load's
                                                           register (the target's block dropped, the J's kept: its
                                                           stub's load in flight must stay so) */
            cross_t = 64 + (int)below(6);
            s_prog[n] = 0x08000000u | (((s_code_va + 4u * (uint32_t)cross_t) >> 2) & 0x03FFFFFFu);
            s_prog[n + 1] = enc_i(0x23, base(), ow_rs, mem_offset(4));
            n += 2;
            crossed = true;
            continue;
        }
        if (cross_t && n > cross_t + 1) {               /* (... behind the target) */
            if (!s_seq_word[cross_t]) {
                s_prog[n++] = enc_i(0x2B, 22, 23, 4 * (uint32_t)cross_t);
            }
            cross_t = 0;
            continue;
        }
        if (s_alt_inv && !asid_seq && r >= 40 && r < 46 && left >= 12) {
            /* ASID 5 in odd passes, 0 in even ones; a load through r24 (ASID
               5's page invalid: its TLBL, the handler on past it, keeps that
               lookup in the TLB's recent lookups), then a JAL to the landing,
               linked through a stub in ASID 0's pass: its mapping must be
               valid to go on. Whole (no branch lands inside) */
            static const uint32_t seq[] = {
                0x32810001u,                            /* andi r1, r20, 1 */
                0x00011180u,                            /* sll r2, r1, 6 */
                0x00010A00u,                            /* sll r1, r1, 8 */
                0x00220821u,                            /* addu r1, r1, r2: 320 (ASID 5) or 0 */
                0x40815000u,                            /* mtc0 r1, EntryHi */
                0x10000001u,                            /* beq zero, zero, +1 */
                0x00000000u,
                0x8F030000u,                            /* lw r3, 0(r24) */
                0x10000001u,                            /* beq zero, zero, +1 (the handler's way back after the
                                                           load's fault: the JAL's block is the same in every pass) */
                0x00000000u,
                0x0C000000u,                            /* jal LAND_VA */
                0x00000000u,
            };
            for (int q = 0; q < (int)(sizeof(seq) / sizeof(seq[0])); q++) {
                s_prog[n + q] = q == 10 ? 0x0C000000u | ((LAND_VA >> 2) & 0x03FFFFFFu) : seq[q];
                s_seq_word[n + q] = true;
                s_seq_inside[n + q] = q > 0;
            }
            n += (int)(sizeof(seq) / sizeof(seq[0]));
            asid_seq = true;
            continue;
        }
        if (r < 12 && left >= 3) {                      /* a branch forward, its slot */
            static const uint8_t ops[] = { 0x04, 0x05, 0x06, 0x07, 0x01, 0x01 };
            uint32_t op = ops[below(sizeof(ops))];
            uint32_t to = 1 + below((uint32_t)(left - 1 < 12 ? left - 1 : 12));    /* (slot + 1 .. ) */
            uint32_t rt = op == 0x01 ? (below(4) == 0 ? 0x10 : 0) | below(2) : src();
            s_prog[n] = enc_i(op, src(), rt, to);
            s_prog[n + 1] = plain(n + 1);
            n += 2;
        } else if ((r < 15 || (s_alt && r < 40)) && left >= 4) {   /* J, JAL forward; JR, JALR to the loop's end */
            uint32_t x = below(4);
            bool jal_land = x >= 2 && s_alt && below(2);    /* (a JAL to the landing: its exit linked through a
                                                           stub; half of them in the ASID they meet, which differs
                                                           from pass to pass) */
            if (s_alt && left >= 6 && (x >= 2 ? !jal_land || below(2) : below(2) == 0)) {   /* (after an ASID's change: the target's page the other
                                                           (before J/JAL forward too: the ASID kept on, a load
                                                           through r24 putting ASID 5's invalid page in the TLB's
                                                           recent lookups before a JAL linked in ASID 0's);
                                                           the interpreter takes the MTC0 on to the next jump: a
                                                           branch first, so the JR starts a block) */
                s_prog[n++] = 0x40805000u | (below(2) ? 28u << 16 : 0);    /* mtc0 gp or zero, EntryHi */
                s_prog[n++] = enc_i(0x04, 0, 0, 1);    /* beq zero, zero, +1 */
                s_prog[n++] = 0;
                left -= 3;
            }
            uint32_t at = s_code_va + 4u * (uint32_t)n;
            uint32_t to = at + 4 * (2 + below((uint32_t)(left - 1)));
            if (x < 2) {
                s_prog[n] = (x ? 0x0C000000u : 0x08000000u) | ((to >> 2) & 0x03FFFFFFu);
            } else if (s_alt) {                         /* (jalr r31, r19 or jal: the landing, which returns; the
                                                           JAL's exit linked through a stub) */
                s_prog[n] = jal_land ? 0x0C000000u | ((LAND_VA >> 2) & 0x03FFFFFFu) : enc_r(19, 0, 31, 0, 0x09);
            } else if (x == 2 && below(4) == 0) {
                s_prog[n] = enc_r(30, 0, 0, 0, 0x08);   /* (jr r30: kseg0 from user mode, an address error,
                                                           though the table has the address from kernel mode;
                                                           in kernel mode the loop's end's other alias) */
            } else {
                s_prog[n] = enc_r(19, 0, x == 3 ? dst() : 0, 0, x == 3 ? 0x09 : 0x08);
            }
            s_prog[n + 1] = plain(n + 1);
            n += 2;
        } else if (r == 15 && left >= 10 && !s_alt) {             /* COP0 sequences, whole (no branch lands inside:
                                                           seq_inside, make_program's end) */
            uint32_t x = dst(), y = 1 + (x % 15), z = 1 + (y % 15), v = 1 + (z % 15);
            int k = n;
            uint32_t pick = below(s_user ? 4 : 9);
            if (pick >= 7 && left < 15) {
                pick = 0;
            }
            if (pick == 8) {                            /* (kernel mode) two loads or two stores through r18, the
                                                           ASID 5 in odd passes and 0 in even ones, an LWL through
                                                           r18, two more through r18, ASID 0 again: its page is
                                                           ASID 0's cached and ASID 5's uncached elsewhere
                                                           (tlb[11]), and the LWL's lookup in C puts the new
                                                           ASID's mapping in the TLB's recent lookups first. A
                                                           translator that keeps an access's page for the next one
                                                           through the same register must not across the MTC0, nor
                                                           from the even pass's cached page (2026-12-15: tried,
                                                           docs/jit-design-2026-12-06.md) */
                static const uint8_t lops[] = { 0x20, 0x21, 0x23, 0x24, 0x25 }, sops[] = { 0x28, 0x29, 0x2B };
                bool stores[2] = { below(2) != 0, below(2) != 0 };     /* (each pair loads or stores) */
                for (int q = 0; q < 4; q++) {
                    if (q == 2) {
                        s_prog[k++] = 0x32810001u;                              /* andi r1, r20, 1 */
                        s_prog[k++] = 0x00011180u;                              /* sll r2, r1, 6 */
                        s_prog[k++] = 0x00010A00u;                              /* sll r1, r1, 8 */
                        s_prog[k++] = 0x00220821u;                              /* addu r1, r1, r2: 320 or 0 */
                        s_prog[k++] = 0x40815000u;                              /* mtc0 r1, EntryHi */
                        s_prog[k++] = enc_i(0x22, 18, 1, (uint32_t)-(int32_t)(1 + below(0x7F)));    /* lwl r1, (r18):
                                                           C's lookup puts the ASID's mapping of the page in the
                                                           TLB's recent lookups, so the next access finds it there */
                    }
                    uint32_t op = stores[q / 2] ? sops[below(sizeof(sops))] : lops[below(sizeof(lops))];
                    int size = (op == 0x23 || op == 0x2B) ? 4 : (op == 0x21 || op == 0x25 || op == 0x29) ? 2 : 1;
                    uint32_t off = q != 2 && below(2) ? mem_offset(size)
                                                      : (uint32_t)(-(int32_t)below(0x80)) & ~(uint32_t)(size - 1);
                                                        /* (the third on r18's page) */
                    s_prog[k++] = enc_i(op, 18, op >= 0x28 ? src() : 3 + 3 * (uint32_t)q + below(3), off);
                }
                s_prog[k++] = 0x40805000u;                                      /* mtc0 zero, EntryHi */
                int at[4] = { k - 11, k - 10, k - 3, k - 2 };   /* (the four accesses) */
                for (int q = 0; q < 4; q++) {           /* (what the loads read, kept: the last pass is ASID 5's;
                                                           r16's random stores stay below +0x100) */
                    uint32_t w = s_prog[at[q]];
                    s_prog[k++] = enc_i(0x2B, 16, (w >> 26) >= 0x28 ? 0 : (w >> 16) & 31, 0x300 + 4 * (uint32_t)q);
                }
            } else if (pick == 7) {                            /* (kernel mode) a loop of stores and a load through kseg0
                                                           with the caches isolated in odd passes or in even ones:
                                                           the same code in blocks of each kind, either first (IRIX's
                                                           cache flushes, blocks for the isolated caches); the load
                                                           at the word the byte store invalidates when isolated */
                uint32_t w = 1 + (v % 15), a = 1 + (w % 15), u = 1 + (a % 15);
                s_prog[k++] = 0x40006000u | x << 16;                            /* mfc0 x, Status */
                s_prog[k++] = enc_i(0x0C, 20, z, 1);                            /* andi z, r20, 1 */
                s_prog[k++] = enc_i(0x0E, z, z, below(2));                      /* xori z, z, 0 or 1 */
                s_prog[k++] = enc_r(0, z, z, 16, 0x00);                         /* sll z, z, 16 (IsC) */
                s_prog[k++] = enc_r(x, z, y, 0, 0x25);                          /* or y, x, z */
                s_prog[k++] = 0x40806000u | y << 16;                            /* mtc0 y, Status */
                s_prog[k++] = enc_i(0x0D, 0, w, 3);                             /* ori w, zero, 3 */
                s_prog[k++] = enc_i(0x09, 16, a, mem_offset(4) & 0xFFF0u);      /* addiu a, r16, off */
                s_prog[k++] = enc_i(0x2B, a, src(), 0);                         /* sw, 0(a) */
                s_prog[k++] = enc_i(0x28, a, src(), 5);                         /* sb, 5(a) */
                s_prog[k++] = enc_i(0x23, a, u, 4);                             /* lw u, 4(a) */
                s_prog[k++] = enc_i(0x09, w, w, 0xFFFF);                        /* addiu w, w, -1 */
                s_prog[k++] = enc_i(0x07, w, 0, (uint32_t)-5 & 0xFFFF);         /* bgtz w, the sw */
                s_prog[k++] = enc_i(0x09, a, a, 12);                            /* addiu a, a, 12 */
                s_prog[k++] = 0x40806000u | x << 16;                            /* mtc0 x, Status */
            } else if (pick >= 4) {                            /* (kernel mode) a software interrupt pending half the
                                                           time (IP0), with IM0 and IEc on: in the block (by MTC0 to
                                                           Status or to Cause, whichever comes second: taken after
                                                           it, the block on to the next instruction, then out;
                                                           Status back after), by MTC0 to Status in a JR's slot or
                                                           by RFE in a JR's slot (IEp on: taken at the target, in
                                                           kernel mode), interrupts off before Cause there (IEc
                                                           stays on from a pass before: the JR's table has the
                                                           target from then); else the block goes on (JR: through
                                                           the table) */
                s_prog[k++] = 0x40006000u | x << 16;                            /* mfc0 x, Status */
                s_prog[k++] = enc_i(0x0D, 0, y, below(2) ? 0x100 : 0);          /* ori y, zero, IP0 or 0 */
                if (pick == 4) {
                    if (below(2)) {
                        s_prog[k++] = 0x40806800u | y << 16;                    /* mtc0 y, Cause */
                        s_prog[k++] = enc_i(0x0D, x, z, 0x0101);                /* ori z, x, IM0 | IEc */
                        s_prog[k++] = 0x40806000u | z << 16;                    /* mtc0 z, Status */
                    } else {
                        s_prog[k++] = enc_i(0x0D, x, z, 0x0101);                /* ori z, x, IM0 | IEc */
                        s_prog[k++] = 0x40806000u | z << 16;                    /* mtc0 z, Status */
                        s_prog[k++] = 0x40806800u | y << 16;                    /* mtc0 y, Cause */
                    }
                    s_prog[k++] = enc_r(src(), src(), v, 0, 0x21);              /* addu v (not x) */
                    s_prog[k++] = 0x40806000u | x << 16;                        /* mtc0 x, Status */
                } else {
                    s_prog[k++] = enc_r(0, x, z, 6, 0x02);                      /* srl z, x, 6 */
                    s_prog[k++] = enc_r(0, z, z, 6, 0x00);                      /* sll z, z, 6 (IEc, KUc off) */
                    s_prog[k++] = 0x40806000u | z << 16;                        /* mtc0 z, Status */
                    s_prog[k++] = 0x40806800u | y << 16;                        /* mtc0 y, Cause */
                    s_prog[k++] = enc_i(0x0D, z, z, pick == 6 ? 0x0104 : 0x0101);   /* ori z, z, IM0 | IEp or IEc */
                    if (pick == 6) {
                        s_prog[k++] = 0x40806000u | z << 16;                    /* mtc0 z, Status */
                        s_prog[k++] = enc_r(19, 0, 0, 0, 0x08);                 /* jr r19 (the loop's end) */
                        s_prog[k++] = 0x42000010u;                              /* rfe */
                    } else {
                        s_prog[k++] = enc_r(19, 0, 0, 0, 0x08);                 /* jr r19 */
                        s_prog[k++] = 0x40806000u | z << 16;                    /* mtc0 z, Status */
                    }
                }
            } else if (pick == 0) {                     /* Status written back: on */
                s_prog[k++] = 0x40006000u | x << 16;    /* mfc0 x, Status; nop; mtc0 x, Status */
                s_prog[k++] = 0;
                s_prog[k++] = 0x40806000u | x << 16;
            } else if (pick == 1) {                     /* the caches isolated around a store and a load (IRIX's
                                                           cache flushes): the block must end at the MTC0 */
                s_prog[k++] = 0x40006000u | x << 16;    /* mfc0 x, Status */
                s_prog[k++] = enc_i(0x0F, 0, y, 0x0001);                        /* lui y, IsC */
                s_prog[k++] = enc_r(y, x, y, 0, 0x25);                          /* or y, y, x */
                s_prog[k++] = 0x40806000u | y << 16;                            /* mtc0 y, Status */
                s_prog[k++] = enc_i(0x2B, 16, src(), mem_offset(4) & ~3u);      /* sw, lw at r16 */
                s_prog[k++] = enc_i(0x23, 16, dst(), mem_offset(4) & ~3u);
                s_prog[k++] = 0x40806000u | x << 16;                            /* mtc0 x, Status */
            } else {                                    /* a scratch page's mapping, always the same (a TLB
                                                           written twice with one mapping isn't shut down) */
                s_prog[k++] = enc_i(0x0F, 0, x, 0x0060);                        /* lui x, 0x0060 */
                s_prog[k++] = 0x40805000u | x << 16;                            /* mtc0 x, EntryHi */
                s_prog[k++] = enc_i(0x0F, 0, y, (DATA_PA + 0x6000) >> 16);      /* lui y, hi */
                s_prog[k++] = enc_i(0x0D, y, y, ((DATA_PA + 0x6000) & 0xF000) | MIPS_LO_V | MIPS_LO_G);
                s_prog[k++] = 0x40801000u | y << 16;                            /* mtc0 y, EntryLo */
                if (below(2)) {
                    s_prog[k++] = 0x42000006u;                                  /* tlbwr */
                } else {
                    s_prog[k++] = enc_i(0x0D, 0, x, (32 + below(32)) << 8);     /* ori x, zero, entry << 8 */
                    s_prog[k++] = 0x40800000u | x << 16;                        /* mtc0 x, Index; tlbwi */
                    s_prog[k++] = 0x42000002u;
                }
            }
            for (int q = n; q < k; q++) {
                s_seq_inside[q] = q > n;
                s_seq_word[q] = true;
            }
            n = k;
        } else if (r < 23 && s_noicache && n > 0) {     /* an instruction behind overwritten (r23's word) */
            uint32_t at = below((uint32_t)n);
            while (at > 0 && s_seq_word[at]) {
                at--;                                   /* (not a sequence's) */
            }
            s_prog[n] = s_seq_word[at] ? 0 : enc_i(0x2B, 22, 23, 4 * at);
            n++;
        } else if (r < 20 && left >= 2) {               /* a load, then an instruction reading it */
            uint32_t rt = dst();
            s_prog[n] = enc_i(below(2) ? 0x23 : 0x22, base(), rt, mem_offset(4));
            switch (below(4)) {
            case 0: s_prog[n + 1] = enc_r(rt, src(), dst(), 0, 0x21); break;
            case 1: s_prog[n + 1] = enc_r(src(), rt, rt, 0, 0x25); break;          /* (reads and writes it) */
            case 2: s_prog[n + 1] = enc_i(0x26, base(), rt, mem_offset(4)); break; /* (LWR merging) */
            default: s_prog[n + 1] = enc_i(0x2B, 16, rt, mem_offset(4)); break;    /* (stores the old value) */
            }
            n += 2;
        } else {
            s_prog[n] = plain(n);
            n++;
        }
    }
    s_prog[n++] = enc_i(0x09, 20, 20, 0xFFFF);          /* addiu r20, r20, -1 */
    s_prog[n] = enc_i(0x07, 20, 0, (uint32_t)(-(n + 1)) & 0xFFFF);  /* bgtz r20, start */
    n++;
    s_prog[n] = plain(n);
    n++;
    s_prog[n++] = enc_i(0x2B, 21, 0, 0x100);            /* sw zero, 0x100(r21): the stop */
    s_prog[n++] = 0x0000000Cu;                          /* SYSCALL (never reached) */
    s_nprog = n;
    /* a branch or jump into a sequence goes to its first word instead (not
       a sequence's own) */
    for (int b = 0; b < n; b++) {
        uint32_t w = s_prog[b], op = w >> 26;
        int t;
        if (s_seq_word[b]) {
            continue;
        }
        if (op == 0x01 || (op >= 0x04 && op <= 0x07)) {
            t = b + 1 + (int16_t)(w & 0xFFFF);
            if (t >= 0 && t < n && s_seq_inside[t]) {
                while (s_seq_inside[t]) {
                    t--;
                }
                s_prog[b] = (w & 0xFFFF0000u) | ((uint32_t)(t - b - 1) & 0xFFFF);
            }
        } else if (op == 0x02 || op == 0x03) {
            t = (int)((((w & 0x03FFFFFFu) << 2) - (s_code_va & 0x0FFFFFFFu)) >> 2);
            if (t >= 0 && t < n && s_seq_inside[t]) {
                while (s_seq_inside[t]) {
                    t--;
                }
                s_prog[b] = (w & 0xFC000000u) | (((s_code_va + 4u * (uint32_t)t) >> 2) & 0x03FFFFFFu);
            }
        }
    }
}

static void put_word(uint32_t pa, uint32_t w)
{
    s.ram[pa] = (uint8_t)(w >> 24);
    s.ram[pa + 1] = (uint8_t)(w >> 16);
    s.ram[pa + 2] = (uint8_t)(w >> 8);
    s.ram[pa + 3] = (uint8_t)w;
}

static const uint32_t s_handler[] = {
    0x3C1B8000u,    /* lui k1, 0x8000 */
    0x377B0090u,    /* ori k1, k1, 0x0090 */
    0x03600008u,    /* jr k1 (HOP_VA: the indirect jumps' table has it from kernel mode) */
    0x00000000u,    /* nop */
    0x401B6800u,    /* HOP_VA: mfc0 k1, cause */
    0x00000000u,    /* nop */
    0x337B007Cu,    /* andi k1, k1, 0x7C */
    0x1760000Cu,    /* bnez k1, +12 (not an interrupt) */
    0x00000000u,    /* nop */
    0x401A7000u,    /* mfc0 k0, epc: an interrupt (the program's IP0): EPC added up at 0x80040FF0 (where it
                       was taken shows), Cause cleared, back to EPC */
    0x3C1B8004u,    /* lui k1, 0x8004 */
    0x8F7B0FF0u,    /* lw k1, 0xFF0(k1) */
    0x00000000u,    /* nop */
    0x035BD021u,    /* addu k0, k0, k1 */
    0x3C1B8004u,    /* lui k1, 0x8004 */
    0xAF7A0FF0u,    /* sw k0, 0xFF0(k1) */
    0x401A7000u,    /* mfc0 k0, epc */
    0x40806800u,    /* mtc0 zero, cause */
    0x03400008u,    /* jr k0 */
    0x42000010u,    /* rfe */
    0x401A7000u,    /* mfc0 k0, epc */
    0x401B6000u,    /* mfc0 k1, status */
    0x00000000u,    /* nop */
    0x337B0008u,    /* andi k1, k1, 8 (KUp) */
    0x13600013u,    /* beqz k1, +19 (from kernel mode) */
    0x00000000u,    /* nop */
    0x0740000Eu,    /* bltz k0, +14 (EPC in kseg) */
    0x00000000u,    /* nop */
    0x401B6800u,    /* mfc0 k1, cause */
    0x00000000u,    /* nop */
    0x337B007Cu,    /* andi k1, k1, 0x7C */
    0x3B7B0008u,    /* xori k1, k1, 8 */
    0x1760000Bu,    /* bnez k1, +11 (not TLBL) */
    0x00000000u,    /* nop */
    0x401B4000u,    /* mfc0 k1, badvaddr */
    0x00000000u,    /* nop */
    0x177A0007u,    /* bne k1, k0, +7 (not a fetch's fault) */
    0x00000000u,    /* nop */
    0x40805000u,    /* mtc0 zero, EntryHi: a fetch's fault in kuseg (ASID 5's invalid page): ASID 0, again */
    0x03400008u,    /* jr k0 */
    0x42000010u,    /* rfe */
    0x0260D021u,    /* addu k0, r19, zero: a user program's fetch from kseg0 (jr r30): on at the loop's end */
    0x03400008u,    /* jr k0 */
    0x42000010u,    /* rfe */
    0x401B6800u,    /* mfc0 k1, cause */
    0x00000000u,    /* nop */
    0x07600003u,    /* bltz k1, +3 (bd) */
    0x275A0004u,    /* addiu k0, k0, 4 */
    0x03400008u,    /* jr k0 */
    0x42000010u,    /* rfe */
    0x275A0004u,    /* bd: addiu k0, k0, 4 */
    0x03400008u,    /* jr k0 */
    0x42000010u,    /* rfe */
};

/* ---- One case ---- */

typedef struct {
    uint32_t r[32], hi, lo, pc, npc, ld_reg, ld_val, status, cause, epc, badvaddr, context, entryhi, index, entrylo, tlb_hash;
    uint64_t clk, hilo, insns, exceptions;
    bool delay;
    uint32_t dev_count, dev_hash, ram_hash, dtag_hash, last;
} result_t;

static uint32_t hash_bytes(const void *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    }
    return h;
}

static void take(result_t *r)
{
    memcpy(r->r, s.cpu.r, sizeof(r->r));
    r->hi = s.cpu.hi;
    r->lo = s.cpu.lo;
    r->pc = s.cpu.pc;
    r->npc = s.cpu.npc;
    r->delay = s.cpu.delay;
    r->ld_reg = s.cpu.ld_reg;
    r->ld_val = s.cpu.ld_reg ? s.cpu.ld_val : 0;
    r->status = s.cpu.status;
    r->cause = s.cpu.cause;
    r->epc = s.cpu.epc;
    r->badvaddr = s.cpu.badvaddr;
    r->context = s.cpu.context;
    r->entryhi = s.cpu.entryhi;
    r->index = s.cpu.index;
    r->entrylo = s.cpu.entrylo;
    r->tlb_hash = hash_bytes(s.cpu.tlb, sizeof(s.cpu.tlb));
    r->clk = s.cpu.clk;
    r->hilo = s.cpu.hilo_ready;
    r->insns = s.cpu.insns;
    r->exceptions = s.cpu.exceptions;
    r->dev_count = s.dev_count;
    r->dev_hash = s.dev_hash;
    r->last = s.last;
    r->ram_hash = hash_bytes(s.ram + DATA_PA, DATA_SIZE);
    r->dtag_hash = hash_bytes(s.cpu.dc.tag, (s.cpu.dc.mask + 1) * 4) ^ hash_bytes(s.cpu.dc.data, (s.cpu.dc.mask + 1) * 4);
}

static int compare(const result_t *a, const result_t *b, int c)
{
    int bad = 0;
#define CMP(f) do { if (a->f != b->f) { if (bad++ < 12) printf("case %d: %s: interpreter %llx, translated %llx\n", c, #f, \
                                                         (unsigned long long)a->f, (unsigned long long)b->f); } } while (0)
    for (int i = 0; i < 32; i++) {
        if (a->r[i] != b->r[i] && bad++ < 12) {
            printf("case %d: r%d: interpreter %08x, translated %08x\n", c, i, a->r[i], b->r[i]);
        }
    }
    CMP(hi); CMP(lo); CMP(pc); CMP(npc); CMP(delay); CMP(ld_reg); CMP(ld_val); CMP(status); CMP(cause); CMP(epc);
    CMP(badvaddr); CMP(context); CMP(entryhi); CMP(index); CMP(entrylo); CMP(tlb_hash); CMP(clk); CMP(hilo); CMP(insns); CMP(exceptions); CMP(dev_count);
    CMP(dev_hash); CMP(ram_hash); CMP(dtag_hash); CMP(last);
#undef CMP
    return bad;
}

static uint64_t s_worst;                                /* (the worst overrun of a slice's end) */
static uint8_t s_ram0[RAM_SIZE];
static mips_t s_cpu0;
static uint32_t s_cache0[sizeof(cache_mem) / 4];

int main(int argc, char **argv)
{
    int cases = argc > 1 ? atoi(argv[1]) : 2000;
    s_rng = argc > 2 ? strtoull(argv[2], NULL, 0) : 0x9E3779B97F4A7C15ull;
    if (!s_rng) {
        s_rng = 1;
    }
    const char *e = getenv("JIT_TEST_SHOW");
    int show = e ? atoi(e) : -1;
    mips_model_t model = { .prid = 0x0230, .icache_kb = 32, .dcache_kb = 32, .iblock = 16, .dblock = 4,
                           .fpu = false, .fcr0 = 0, .fpu_irq = 0 };
    mips_bus_t bus = { .ctx = NULL, .fetch = bus_fetch, .read = bus_read, .write = bus_write, .peek = bus_peek,
                       .ram = s_units, .ram_units = RAM_SIZE >> 12, .ram_shift = 12, .ram_last = &s.last,
                       .ram_read_wait = WAIT_RAM };
    if (mips_cache_bytes(&model) > sizeof(cache_mem)) {
        printf("cache memory too small\n");
        return 2;
    }
    mips_init(&s.cpu, &model, &bus, cache_mem);
    static void *state;
    state = malloc(mips_jit_state_bytes());
    uint32_t arena_bytes = 1u << 20;                    /* (JIT_TEST_ARENA_KB: 8 MB puts the blocks past a jal's
                                                           reach from the routines in its middle: the far forms) */
    if (getenv("JIT_TEST_ARENA_KB")) {
        arena_bytes = (uint32_t)atoi(getenv("JIT_TEST_ARENA_KB")) << 10;
    }
    void *arena = malloc(arena_bytes);
    if (!state || !arena || !mips_jit_init(&s.cpu, state, arena, arena_bytes)) {
        printf("no translator\n");
        return 2;
    }
    s.cpu.jit->hot = 0;
    int failed = 0, intr_cases = 0;
    uint64_t insns_all = 0, blocks_all = 0;
    for (int c = 0; c < cases; c++) {
        if (c == cases / 2) {                           /* (the second half: no I-cache, code overwritten) */
            s_noicache = true;
            model.icache_kb = 0;
            mips_init(&s.cpu, &model, &bus, cache_mem);
            if (!mips_jit_init(&s.cpu, state, arena, arena_bytes)) {
                printf("no translator\n");
                return 2;
            }
            s.cpu.jit->hot = 0;
        }
        /* the machine */
        memset(s.ram, 0, sizeof(s.ram));
        for (uint32_t a = DATA_PA; a < DATA_PA + DATA_SIZE; a += 4) {
            put_word(a, rnd());
        }
        put_word(DATA_PA + 0xFF0, 0);                   /* (the handler's sum of the interrupts' EPCs) */
        for (uint32_t k = 0; k < sizeof(s_handler) / 4; k++) {
            put_word(0x80 + 4 * k, s_handler[k]);
        }
        for (uint32_t u = 0; u < RAM_SIZE >> 12; u++) {
            s_units[u] = s.ram + (u << 12);
        }
        if (below(4) == 0) {                            /* (a page of data not the bus's RAM: the helpers) */
            s_units[(DATA_PA >> 12) + below(DATA_SIZE >> 12)] = NULL;
        }
        s.last = rnd();
        put_word(0x0, 0x08000020u);                     /* UTLB vector: j 0x80000080 */
        put_word(0x4, 0);
        CODE_PA = below(2) ? 0x11000u : 0x11F00u;       /* (the second: blocks linked across a page, one page written) */
        s_spin = below(4) == 0;
        s_spin_jr = (int)below(3);
        bool uncached = below(4) == 0;
        s_user = below(4) == 0;
        s_alt = s_user && below(2) == 0;
        s_alt_inv = s_alt && below(1000) < 500;         /* (not below(2): its bit followed s_alt's) */
        s_code_va = s_user ? USER_VA | (CODE_PA & 0xFFFu) : (uncached ? 0xA0000000u : 0x80000000u) | CODE_PA;
        s_ow = enc_i(0x09, src(), dst(), below(0x10000));
        make_program();
        for (int k = 0; k < s_nprog; k++) {
            put_word(CODE_PA + 4u * (uint32_t)k, s_prog[k]);
        }
        if (s_alt) {                                    /* (the landings: jr r31; ASID 5's counts) */
            put_word(LAND0_PA, enc_r(31, 0, 0, 0, 0x08));
            put_word(LAND0_PA + 4, 0);
            put_word(LAND5_PA, enc_r(31, 0, 0, 0, 0x08));
            put_word(LAND5_PA + 4, enc_i(0x09, 28, 28, 1));        /* addiu gp, gp, 1 (a count nothing else writes) */
        }
        uint32_t code_va = s_code_va;
        /* (J/JAL's targets take the segment's top bits from the PC: kseg0's
           or kseg1's as the code's) */
        mips_reset(&s.cpu);
        s.cpu.status = (s_user && !s_alt && below(2) ? 0 : MIPS_SR_CU0) | (s_user ? MIPS_SR_KUC : 0);   /* BEV off,
                                                           interrupts off; user mode without CP0 half the time
                                                           (CpU), not with ASIDs changing */
        s.cpu.cause = 0;
        for (int i = 1; i < 32; i++) {
            uint32_t v = rnd();
            switch (below(4)) {
            case 0: v &= 0xFF; break;
            case 1: v = below(2) ? 0x7FFFFFF0u + below(32) : 0x80000000u + below(16); break;
            default: break;
            }
            s.cpu.r[i] = v;
        }
        s.cpu.r[16] = 0x80000000u | (DATA_PA + 0x100);
        s.cpu.r[17] = 0xA0000000u | (DATA_PA + 0x800);
        s.cpu.r[18] = 0x00400F80u;                      /* (a TLB page, then the read-only one: stores there fault) */
        s.cpu.r[19] = s_alt ? LAND_VA : code_va + 4u * BODY;     /* (the loop's end, or the landing) */
        s.cpu.r[20] = 3;
        s.cpu.r[21] = s_user ? 0x00200000u : 0xA0000000u | DEV_BASE;     /* (user mode: a TLB page, uncached) */
        s.cpu.r[24] = s_alt ? (LAND_VA & ~0xFFFu) | 0xF00u : 0xC0001F00u;    /* (kseg2: a page, then one not mapped;
                                                           with the landing, its page: loads look its mapping up
                                                           in the current ASID, stores fault, no D) */
        s.cpu.r[28] = 5u << 6;                          /* (an ASID for EntryHi) */
        s.cpu.r[29] = 0x00403000u;                      /* (the invalid page and an uncached one, both onto data the
                                                           D-cache holds through kseg0) */
        s.cpu.r[26] = s.cpu.r[27] = 0;
        s.cpu.r[25] = 2000;                             /* (the tight loop's passes) */
        s.cpu.r[22] = code_va;                          /* (the body: overwritten through it; the JR spin's start) */
        s.cpu.r[30] = s_user ? HOP_VA : (s.cpu.r[19] ^ 0x20000000u);     /* (kseg0 <-> kseg1: the same page) */
        s.cpu.r[23] = s_ow;                             /* (an ADDIU to write there) */
        s.cpu.hi = rnd();
        s.cpu.lo = rnd();
        s.cpu.pc = code_va;
        s.cpu.npc = code_va + 4;
        s.cpu.delay = false;
        s.cpu.ld_reg = 0;
        s.cpu.clk = 0xFFFFFFFFull - below(0x800);      /* (the clock's low word wraps during the case) */
        s.cpu.hilo_ready = 0;
        s.cpu.entryhi = 0;
        /* the TLB: 0x00400000 valid and writable (ASID 0's only), 0x00401000
           read only, 0x00402000 invalid; 0xC0001000 kseg2; the user mode
           program's pages and the device's (uncached) */
        /* (in the wired entries 0-7: TLBWR never replaces them) */
        s.cpu.tlb[0].hi = 0x00400000u;
        s.cpu.tlb[0].lo = (DATA_PA + 0x4000) | MIPS_LO_D | MIPS_LO_V;
        s.cpu.tlb[3].hi = 0xC0001000u;
        s.cpu.tlb[3].lo = (DATA_PA + 0x8000) | MIPS_LO_D | MIPS_LO_V | MIPS_LO_G;
        for (int k = 0; k < 2; k++) {
            s.cpu.tlb[4 + k].hi = s_user ? USER_VA + 0x1000u * (uint32_t)k : 0x80000000u + 0x1000u * (uint32_t)k;
            s.cpu.tlb[4 + k].lo = ((CODE_PA & ~0xFFFu) + 0x1000u * (uint32_t)k) | MIPS_LO_D | MIPS_LO_V | MIPS_LO_G;
        }
        if (!s_user) {                                  /* (ASID 5's page, which TLBR at Index 10 makes EntryHi's:
                                                           the ASID changed in kernel code without MTC0) */
            s.cpu.tlb[10].hi = 0x00404000u | 5u << 6;
            s.cpu.tlb[10].lo = (DATA_PA + 0x4000) | MIPS_LO_D | MIPS_LO_V;
            s.cpu.tlb[11].hi = 0x00400000u | 5u << 6;     /* (r18's page in ASID 5: uncached, elsewhere) */
            s.cpu.tlb[11].lo = (DATA_PA + 0x6000) | MIPS_LO_N | MIPS_LO_D | MIPS_LO_V;
            if (below(2)) {
                s.cpu.index = 10u << 8;
            }
        }
        if (s_alt) {                                    /* (the landing's page by ASID; no TLB writes then) */
            s.cpu.tlb[8].hi = LAND_VA & ~0xFFFu;
            s.cpu.tlb[8].lo = (LAND0_PA & ~0xFFFu) | MIPS_LO_V;
            s.cpu.tlb[9].hi = (LAND_VA & ~0xFFFu) | 5u << 6;
            s.cpu.tlb[9].lo = s_alt_inv ? LAND0_PA & ~0xFFFu : (LAND5_PA & ~0xFFFu) | MIPS_LO_V;
        }
        s.cpu.tlb[7].hi = 0x00403000u;
        s.cpu.tlb[7].lo = DATA_PA | MIPS_LO_N | MIPS_LO_D | MIPS_LO_V | MIPS_LO_G;
        s.cpu.tlb[6].hi = s_user ? 0x00200000u : 0x80002000u;
        s.cpu.tlb[6].lo = DEV_BASE | MIPS_LO_N | MIPS_LO_D | MIPS_LO_V | MIPS_LO_G;
        s.cpu.tlb[1].hi = 0x00401000u;
        s.cpu.tlb[1].lo = (DATA_PA + 0x5000) | MIPS_LO_V | MIPS_LO_G;
        s.cpu.tlb[2].hi = 0x00402000u;
        s.cpu.tlb[2].lo = DATA_PA | MIPS_LO_G;        /* (invalid, onto data the D-cache holds) */
        mips_tlb_changed(&s.cpu);
        /* the caches: the I-cache holds the program and the handler, the
           D-cache empty */
        memset(cache_mem, 0, sizeof(cache_mem));
        for (int k = 0; k < s_nprog && s.cpu.ic.tag; k++) {
            uint32_t pa = CODE_PA + 4u * (uint32_t)k, i = (pa >> 2) & s.cpu.ic.mask;
            s.cpu.ic.tag[i] = pa | 1;
            s.cpu.ic.data[i] = s_prog[k];
        }
        for (uint32_t pa = DATA_PA; pa < DATA_PA + 0x1000; pa += 4) {   /* (the D-cache holds the first 4 KB of data) */
            uint32_t i = (pa >> 2) & s.cpu.dc.mask;
            bus_peek(NULL, pa, &s.cpu.dc.data[i]);
            s.cpu.dc.tag[i] = pa | 1;
        }
        for (uint32_t k = 0; k < 0x80 / 4 + sizeof(s_handler) / 4 && s.cpu.ic.tag; k++) {    /* (the vectors, the handler) */
            uint32_t pa = 4 * k, i = (pa >> 2) & s.cpu.ic.mask;
            bus_peek(NULL, pa, &s.cpu.ic.data[i]);
            s.cpu.ic.tag[i] = pa | 1;
        }
        for (int k = 0; s_alt && k < 4 && s.cpu.ic.tag; k++) {             /* (the landings) */
            uint32_t pa = (k < 2 ? LAND0_PA : LAND5_PA) + 4u * (uint32_t)(k & 1), i = (pa >> 2) & s.cpu.ic.mask;
            bus_peek(NULL, pa, &s.cpu.ic.data[i]);
            s.cpu.ic.tag[i] = pa | 1;
        }
        s.dev_count = 0;
        s.dev_hash = 0;
        if (c == show) {
            for (int k = 0; k < s_nprog; k++) {
                char t[96];
                mips_disasm(s_prog[k], code_va + 4u * (uint32_t)k, t, sizeof(t));
                printf("%08x  %08x  %s\n", code_va + 4u * (uint32_t)k, s_prog[k], t);
            }
        }
        memcpy(s_ram0, s.ram, sizeof(s.ram));
        s_cpu0 = s.cpu;
        memcpy(s_cache0, cache_mem, sizeof(cache_mem));
        uint32_t last0 = s.last;

        /* the interpreter */
        result_t a, b;
        s.cpu.jit_on = false;
        static struct { uint64_t insns, clk; uint32_t pc; } tr[20000];
        int ntr = 0;
        if (c == show) {                                /* (each instruction's PC and clock after it) */
            uint64_t end = s.cpu.clk + 200000;
            while (s.cpu.clk < end && !at_stop(s.cpu.pc) && ntr < 20000) {
                mips_run(&s.cpu, s.cpu.clk + 1);
                tr[ntr].insns = s.cpu.insns - s_cpu0.insns;
                tr[ntr].clk = s.cpu.clk;
                tr[ntr++].pc = s.cpu.pc;
                if (ntr <= 4) {
                    printf("interpreter: from clock %llx: after %d: PC %08x clock %llx, I-tag at 80010000 %08x\n",
                           (unsigned long long)s_cpu0.clk, ntr, s.cpu.pc, (unsigned long long)s.cpu.clk,
                           s.cpu.ic.tag ? s.cpu.ic.tag[(CODE_PA >> 2) & s.cpu.ic.mask] : 0);    /* (none: the second half) */
                }
            }
        } else {
            mips_run(&s.cpu, s.cpu.clk + 200000);
        }
        take(&a);
        if (s.ram[DATA_PA + 0xFF0] | s.ram[DATA_PA + 0xFF1] | s.ram[DATA_PA + 0xFF2] | s.ram[DATA_PA + 0xFF3]) {
            intr_cases++;                               /* (the handler's sum of the interrupts' EPCs) */
        }
        /* translated, from the same state */
        memcpy(s.ram, s_ram0, sizeof(s.ram));
        memcpy(cache_mem, s_cache0, sizeof(cache_mem));
        s.cpu = s_cpu0;
        s.dev_count = 0;
        s.dev_hash = 0;
        s.last = last0;
        mips_jit_flush(&s.cpu);
        s.cpu.jit_on = true;
        uint64_t blocks0 = s.cpu.jit->st.block_insns;
        if (c == show) {                                /* (block by block, against the interpreter's) */
            uint64_t end = s.cpu.clk + 200000;
            int k = 0, said = 0;
            while (s.cpu.clk < end && !at_stop(s.cpu.pc)) {
                uint32_t pc0 = s.cpu.pc;
                uint64_t i0 = s.cpu.insns - s_cpu0.insns;
                mips_run(&s.cpu, s.cpu.clk + 1);
                uint64_t n = s.cpu.insns - s_cpu0.insns;
                while (k < ntr && tr[k].insns < n) {
                    k++;
                }
                if (k < ntr && tr[k].insns == n && (tr[k].clk != s.cpu.clk || tr[k].pc != s.cpu.pc) && said++ < 3) {
                    printf("after %llu instructions (from %08x, %llu): interpreter PC %08x clock %llx, translated PC %08x "
                           "clock %llx\n", (unsigned long long)n, pc0, (unsigned long long)i0, tr[k].pc,
                           (unsigned long long)tr[k].clk, s.cpu.pc, (unsigned long long)s.cpu.clk);
                }
            }
        } else {
            /* in slices of 50-300 clocks: a chain of linked blocks must go
               back to the dispatcher at a slice's end (one block past it at
               most) */
            uint64_t end = s.cpu.clk + 200000, worst = 0;
            while (s.cpu.clk < end && !at_stop(s.cpu.pc)) {
                uint64_t u = s.cpu.clk + 50 + below(250);
                mips_run(&s.cpu, u);
                if (s.cpu.clk > u && s.cpu.clk - u > worst) {
                    worst = s.cpu.clk - u;
                }
            }
            if (worst > s_worst) {
                s_worst = worst;
            }
            if (worst > 1000) {
                printf("case %d: a slice overran its end by %llu clocks\n", c, (unsigned long long)worst);
                failed++;
            }
        }
        take(&b);
        blocks_all += s.cpu.jit->st.block_insns - blocks0;
        insns_all += b.insns - s_cpu0.insns;
        if (!at_stop(a.pc)) {
            printf("case %d: the interpreter didn't reach the stop (PC %08x; Cause %08x, EPC %08x, BadVAddr %08x, EntryHi "
                   "%08x, Status %08x)\n", c, a.pc, a.cause, a.epc, a.badvaddr, a.entryhi, a.status);
            failed++;
            continue;
        }
        if (compare(&a, &b, c)) {
            failed++;
            if (failed >= 5) {
                break;
            }
        }
    }
    char rep[512];
    mips_jit_report(&s.cpu, rep, sizeof(rep));
    printf("%d cases, %d different; %.1f%% of the translated runs' instructions in blocks; slices overran their end by "
           "%llu clocks at most; %d with interrupts\n%s\n", cases, failed,
           insns_all ? 100.0 * (double)blocks_all / (double)insns_all : 0.0, (unsigned long long)s_worst, intr_cases, rep);
    return failed ? 1 : 0;
}
