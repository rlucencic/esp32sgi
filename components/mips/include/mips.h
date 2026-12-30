#pragma once

/*
 * A MIPS CPU, interpreted, platform independent: MIPS I with the R3000A's
 * system coprocessor (CP0: its 64-entry TLB, the KU/IE stack, RFE, cache
 * isolation and swapping) and the R3010A's floating point (CP1), the IRIS
 * Indigo R3000's (IP12) pair. Written from the IDT R30xx Family Software
 * Reference Manual (1994), the IDT79R3051 Family Hardware User's Manual
 * (1991) and the IDT R3000A/R3010A data sheets; their errata in
 * docs/hardware.md. MIPS III (the R4000) can be a later model of the same
 * core: the registers here are 32 bits, as the Tab5's RISC-V is.
 *
 * It knows nothing of the machine around it: every access goes through the
 * bus callbacks with a physical address (after the segments and the TLB),
 * the six interrupt inputs and the coprocessor condition inputs come in
 * through mips_set_irq() and mips_set_cpcond(). A failed fetch or read is
 * the bus error exception (IBE, DBE); a store can't take one on the R3000
 * (its write buffer: [R30xx] table 3.2), so the machine reports a failed
 * write itself (the IP12's PIC raises an interrupt).
 *
 * The caches are modelled as the hardware has them: direct mapped, a tag
 * and valid bit and the data per word, write-through, refilled from memory
 * on a miss, served from on a hit; IsC (isolation) and SwC (swap) as the
 * manuals describe (docs/plan.md has why). A cached fetch or load that hits
 * makes no bus access.
 *
 * Time is the CPU's clocks (mips_t.clk): one an instruction, MULT/DIV's
 * results interlocked (12 and 36 clocks), the FPU's latencies, plus what
 * the bus callbacks add for wait states and cache refills.
 */
#include <stdbool.h>
#include <stdint.h>

/* Cause.ExcCode */
enum {
    MIPS_EXC_INT = 0,
    MIPS_EXC_MOD = 1,                   /* TLB modification (a store to a page without D) */
    MIPS_EXC_TLBL = 2,                  /* TLB miss or invalid entry: fetch or load */
    MIPS_EXC_TLBS = 3,                  /* ... store */
    MIPS_EXC_ADEL = 4,                  /* address error: fetch or load */
    MIPS_EXC_ADES = 5,                  /* ... store */
    MIPS_EXC_IBE = 6,                   /* bus error: fetch */
    MIPS_EXC_DBE = 7,                   /* ... load */
    MIPS_EXC_SYS = 8,
    MIPS_EXC_BP = 9,
    MIPS_EXC_RI = 10,                   /* reserved instruction */
    MIPS_EXC_CPU = 11,                  /* coprocessor unusable */
    MIPS_EXC_OV = 12,                   /* arithmetic overflow */
    MIPS_EXC_TR = 13,                   /* trap (MIPS II/III Tcc) */
};

/* Status (SR) */
#define MIPS_SR_IEC     0x00000001u
#define MIPS_SR_KUC     0x00000002u     /* 1: user mode */
#define MIPS_SR_IM      0x0000FF00u
#define MIPS_SR_ISC     0x00010000u     /* isolate the D-cache */
#define MIPS_SR_SWC     0x00020000u     /* swap the caches */
#define MIPS_SR_PZ      0x00040000u
#define MIPS_SR_CM      0x00080000u     /* the last isolated load missed */
#define MIPS_SR_PE      0x00100000u
#define MIPS_SR_TS      0x00200000u     /* TLB shutdown */
#define MIPS_SR_BEV     0x00400000u     /* boot exception vectors */
#define MIPS_SR_RE      0x02000000u
#define MIPS_SR_CU0     0x10000000u     /* ... CU3 0x80000000 */
#define MIPS_SR_CU1     0x20000000u

/* Cause */
#define MIPS_CAUSE_BD   0x80000000u
#define MIPS_CAUSE_CE   0x30000000u
#define MIPS_CAUSE_IP   0x0000FF00u     /* 15:10 the six inputs, 9:8 software */

/* The TLB */
#define MIPS_TLB_ENTRIES    64
#define MIPS_TLB_WIRED      8           /* Random never picks entries 0-7 */
#define MIPS_TLB_CACHE      256         /* mips_t's table of recent lookups */
#define MIPS_JIT_MEMO       8           /* mips_t's slots of a block's pages by base register (the translator's) */
#define MIPS_TLB_BUCKETS    64          /* mips_t's index of the entries by VPN */
#define MIPS_LO_N       0x00000800u     /* non-cacheable */
#define MIPS_LO_D       0x00000400u     /* dirty: writable */
#define MIPS_LO_V       0x00000200u     /* valid */
#define MIPS_LO_G       0x00000100u     /* global: any ASID */

/* FCR31 (the R3010's control/status register) */
#define MIPS_FCR31_RM       0x00000003u
#define MIPS_FCR31_FLAGS    0x0000007Cu
#define MIPS_FCR31_ENABLES  0x00000F80u
#define MIPS_FCR31_CAUSE    0x0001F000u
#define MIPS_FCR31_UNIMP    0x00020000u     /* "unimplemented operation": the software emulator's */
#define MIPS_FCR31_C        0x00800000u     /* the compare result: bc1t/bc1f (CpCond1) */

/* The model: what differs between implementations and systems */
typedef struct {
    uint32_t prid;                      /* PRId: the R3000A's 0x0230 */
    int icache_kb, dcache_kb;           /* 0: none; the Indigo's 32 and 32 */
    int iblock, dblock;                 /* words a miss refills (1, 4, 8, 16, 32: the R3000A's
                                           reset options; 0 is 1) */
    bool fpu;                           /* an R3010 on coprocessor 1 */
    uint32_t fcr0;                      /* its FCR0 (Imp 3; 0 with no FPU) */
    int fpu_irq;                        /* the interrupt input its interrupt drives (the IP12's 0) */
    bool mips3;                         /* MIPS III (64-bit R4000/R4400; requires -DMIPS_III) */
#ifdef MIPS_III
    uint32_t config;                    /* Config reset straps, bits 31:6 */
#endif
} mips_model_t;

/* The machine's side. Addresses are physical, values big-endian numbers of
 * `size` bytes from that address within one word (1, 2 or 4; stores also
 * 3: SWL and SWR's three-byte stores). A non-zero return from fetch or read
 * is a bus error. The callbacks may add wait states to mips_t.clk.
 */
typedef struct {
    void *ctx;
    int (*fetch)(void *ctx, uint32_t pa, uint32_t *insn);
    int (*read)(void *ctx, uint32_t pa, int size, uint32_t *value);
    void (*write)(void *ctx, uint32_t pa, int size, uint32_t value);
    /* Optional: the word at pa (aligned) of plain memory (RAM, ROM), read
       without side effects or wait states; nonzero for anything else (a
       device's register). The wait-loop skip needs it */
    int (*peek)(void *ctx, uint32_t pa, uint32_t *word);
    /* Optional (the translator's stores, MIPS_JIT builds; the wait-loop
       skip's instruction reads, which take it for the memory peek reads):
       plain RAM as host-order words in units of 1 << ram_shift bytes from
       physical 0, ram[pa >> ram_shift] (ram_units of them, 4-aligned;
       NULL: not RAM) plus pa's offset in its unit: the word at an aligned
       pa is its value, the byte at pa the host's byte pa ^ 3, the halfword
       the host's halfword pa ^ 2 (a little-endian host; big-endian bytes
       until 2026-12-16). A store there must be just that: no wait states
       (the R3000's write buffer) and no side effect but, if ram_last is set,
       the store's bytes merged into *ram_last as into a word at pa (the
       IP12's memory bus keeps the last word written). The machine may change
       the entries, not where the table is */
    uint8_t *const *ram;
    uint32_t ram_units;
    uint32_t ram_shift;
    uint32_t *ram_last;
    /* (with `ram`, MIPS_JIT builds) a fetch or read there through `fetch`
       or `read` (any size) must be just its bytes and this many clocks
       added to mips_t.clk: the translator refills the D-cache from RAM and
       reads it uncached itself, the interpreter refills both caches from it */
    uint32_t ram_read_wait;
} mips_bus_t;

/* The wait-loop skip (mips_wait.c): a loop of up to MIPS_WAIT_MAX
 * instructions that only reads plain memory and registers and comes back to
 * its start with the registers it started with (a fixed point) spins the
 * same until something outside the CPU changes memory or interrupts it, and
 * neither happens inside a slice of mips_run() (the machine's devices run
 * between slices): the rest of the slice passes without it. IRIX's idle loop
 * (two loads, two branches) was ~94% of the instructions its boot ran. A
 * delay loop of two instructions counting a register down (`bgtz rX, .` or
 * `bne rX, zero, .` with `addiu rX, rX, -1` in the delay slot: the PROM's
 * waits) passes whole turns at once, as many as fit in the slice, each the
 * clocks one took
 */
#define MIPS_WAIT_MAX       32          /* a loop's instructions, the paths it doesn't take included */
#define MIPS_WAIT_EVERY     64          /* instructions between checks */
enum {
    MIPS_WAIT_NO_MOVED,                 /* the PC moved on since the last check */
    MIPS_WAIT_NO_STATE,                 /* a delay slot, a load in flight, an interrupt due, the caches isolated */
    MIPS_WAIT_NO_FIND,                  /* no branch back to the PC */
    MIPS_WAIT_NO_PASS,                  /* a pass leaves the loop, stores, faults, misses the D-cache... */
    MIPS_WAIT_NO_COUNTS,                /* no fixed point: the loop counts */
    MIPS_WAIT_NO_QUIET,                 /* near where the last checks found no wait, not long after */
    MIPS_WAIT_NO_N
};
#define MIPS_WAIT_QUIET_MIN 256         /* clocks without checks in a 128-byte stretch whose check found no */
#define MIPS_WAIT_QUIET_MAX 32768       /* wait, doubling (up to ~1 ms) while the checks there find none */
/* stretches remembered (by PC >> 7): IRIX's busy code spreads over more
   than 32, whose evictions sent checks that find no loop back to scan
   (2026-12-09, sgi_host's IRIX to 72 s with plays: 3.18 M of them with
   32, 2.07 M with 256, the run the same; the interpreter's to 60 s one
   skip of 14,586 a little later) */
#define MIPS_WAIT_QUIETS    256
typedef struct {
    uint32_t start, end;                /* the loop found last: [start, end) (VAs; end 0: none) */
    uint32_t pa;                        /* start's physical address then */
    bool dead;                          /* it isn't a wait loop (its code does more) */
    uint32_t near;                      /* the PC the last check saw (checks only while the CPU stays near) */
    uint32_t words[MIPS_WAIT_MAX];      /* its instructions */
    struct mips_quiet {
        uint64_t until;                 /* no checks in the stretch before this clock (its last found no wait) */
        uint32_t tag, len;              /* PC >> 7 + 1 (0: none); the next quiet's length */
    } quiet[MIPS_WAIT_QUIETS];
    uint64_t skips, clocks;             /* slices' ends reached so, the clocks they passed */
    uint64_t countdowns, turns;         /* countdowns passed (mips_wait.c), their turns */
    uint64_t no[MIPS_WAIT_NO_N];        /* checks that didn't skip, by why (MIPS_WAIT_NO_*) */
} mips_wait_t;

/* A cache: per word its physical address | 1 while valid (0 invalid) and
 * its data, side by side (since 2026-12-16: an access reads one of the
 * host's cache lines, not one in each of two arrays; the Tab5's core 1
 * read a data line into its L1 for every MIPS instruction at a play's
 * start, docs/jit-design-2026-12-06.md)
 */
typedef struct {
    uint32_t tag, data;
} mips_cword_t;

typedef struct {
    mips_cword_t *w;                    /* the words (8-byte aligned) */
    uint32_t mask;                      /* words - 1 (no cache: w NULL) */
    uint32_t block;                     /* refill words */
} mips_cache_t;

typedef struct mips {
    uint32_t r[32];                     /* r[0] stays 0 */
    uint32_t hi, lo;
    uint32_t pc;                        /* the next instruction */
    uint32_t npc;                       /* the one after it (a branch's target in its delay slot) */
    bool delay;                         /* pc is a delay slot (the instruction before was a branch
                                           or jump, taken or not) */
    /* The load delay: a load (or MFC0, MFC1, CFC1) writes its register after
       the next instruction has read its operands; the next instruction's
       own write to it wins. ld_reg 0: none in flight */
    uint8_t ld_reg, nld_reg;
    uint32_t ld_val, nld_val;
    uint64_t clk;                       /* the CPU's clocks since power-on */
    uint64_t until;                     /* mips_run()'s end (mips_end_run() makes it now) */
    /* (the translator's) where a chain of linked blocks goes back to the
       dispatcher: the low word of a clock, compared as a signed difference;
       lowered with until, and to now when an interrupt becomes due */
    uint32_t chain_end;
    uint32_t chain_insns;               /* (its) instructions a chain's linked blocks ran */
    uint64_t hilo_ready;                /* the clock MULT/DIV's results are there */
    uint64_t fpu_ready;                 /* ... and the FPU's last operation's */

    /* CP0 */
    uint32_t index, entrylo, entryhi, context, badvaddr, status, cause, epc;
    uint64_t random_epoch;              /* the clock Random was 63 */
    uint8_t irq;                        /* the six interrupt inputs (bit n: Int n), levels */
    uint8_t cpcond;                     /* the CpCond0-3 inputs (bit n) */
    struct { uint32_t hi, lo; } tlb[MIPS_TLB_ENTRIES];

    mips_cache_t ic, dc;                /* the I- and D-cache */
    mips_cache_t *icur, *dcur;          /* the ones fetches and data use (swapped by SwC) */

    /* CP1: the R3010. 32 32-bit registers; a double in an even/odd pair, the
       even one its low word */
    uint32_t fpr[32];
    uint32_t fcr31;
    uint8_t fpu_line;                   /* its interrupt output (bit model.fpu_irq of the inputs) */

    mips_model_t model;
    mips_bus_t bus;

    uint64_t insns;                     /* instructions executed */
    uint64_t exceptions;                /* exceptions taken */
    uint8_t last_exc;                   /* the last one's ExcCode */
    /* The first TLB shutdown, for debugging: the two entries that matched,
       the address and the instruction (ts_e[0] < 0: none yet) */
    int8_t ts_e[2];
    uint32_t ts_va, ts_pc, ts_hi[2], ts_lo[2];
    bool exc_taken;                     /* (the instruction under way took one) */
    /* A hook before each instruction (NULL: none): traces, breakpoints */
    void (*hook)(struct mips *m);
    /* The debugger (emudbg.h): NULL without one */
    void *dbg;
    const uint8_t *dbg_map;
#ifdef MIPS_III
    /* 64-bit MIPS III (R4000/R4400) state: kept separate from r[32] so the
     * R3000A interpreter and RISC-V JIT offsets stay untouched */
    uint64_t r64[32], hi64, lo64;
    uint32_t entrylo1, pagemask, wired, compare, config, lladdr, errorepc;
    bool llbit;
    struct { uint32_t hi, lo0, lo1, mask; } tlb3[48];
#endif
    /* The wait-loop skip: on while set and the bus has peek (the machine's
       choice; off after mips_init()) */
    bool wait_skip;
    mips_wait_t wait;
    /* The translating core (MIPS_JIT builds, mips_jit_init()): runs while
       jit_on and no hook is set */
    struct mips_jit *jit;
    bool jit_on;
    /* (to debug the translator) a cached fetch's miss costs no clocks, as
       translated code counts them: the interpreter's runs then compare with
       translated ones of one instruction a block clock for clock */
    bool fetch_hit;
    /* The TLB's recent lookups (a cache, no state the CPU shows): by VPN,
       direct mapped, each the VPN and ASID looked up and the EntryLo that
       matched; a TLB write empties the slots of the entry's old VPN and its
       new one (a duplicate it makes is then found by the full compare), a
       shutdown all of them. Written directly, the TLB needs
       mips_tlb_changed(). Translated code reads it too (tlbc_lo right after
       tlbc_key). (Last: the fields translated code reaches through s0 stay
       within a 12-bit offset) */
    /* (the translator's, MIPS_JIT builds) a block's pages by base register:
       the first load or store through a register in a block writes its
       group's slot (the VPN, the physical address and the bus's RAM's host
       address less the virtual one; VPN ~0: none), the later ones in the
       same block use it while their VPN is the same. No state the CPU
       shows: a block's first access always writes it again, a call into C
       from the loads' and stores' routines empties them all. (Right before
       tlbc_key: translated code reaches it from s3) */
    uint32_t jit_memo[MIPS_JIT_MEMO][4];
    uint32_t tlbc_key[MIPS_TLB_CACHE];  /* VPN | ASID (bits 0-5 clear; 1: empty) */
    uint32_t tlbc_lo[MIPS_TLB_CACHE];
    /* The TLB's entries by VPN (an index, no state the CPU shows): entry e
       is bit e & 31 of word 2 * b + (e >> 5), b its VPN's bucket; TLBWI and
       TLBWR keep it, mips_tlb_changed() makes it again from tlb[]. A search
       compares only the entries its VPN's bucket names, in their order
       (since 2026-12-10: the 64-entry scan was ~5% of the Tab5's core 1 at a
       play's start). (After the recent lookups: the same reason) */
    uint32_t tlb_vpn[2 * MIPS_TLB_BUCKETS];
} mips_t;

/* The bytes the caches need (the machine provides them, aligned to 8 at
 * least: a word's tag and data then share one of the host's cache lines) */
uint32_t mips_cache_bytes(const mips_model_t *model);
/* Power-on: registers 0, the caches invalid, TLB entries that match nothing
 * (VPNs in kseg0), then the reset exception. cache_mem: mips_cache_bytes()
 * of them (NULL if that is 0)
 */
void mips_init(mips_t *m, const mips_model_t *model, const mips_bus_t *bus, void *cache_mem);
/* The same with each cache's memory apart (mips_icache_bytes() and
 * mips_dcache_bytes()): two blocks find room where one twice their size
 * doesn't (the Tab5's internal RAM)
 */
uint32_t mips_icache_bytes(const mips_model_t *model);
uint32_t mips_dcache_bytes(const mips_model_t *model);
void mips_init_split(mips_t *m, const mips_model_t *model, const mips_bus_t *bus, void *icache_mem,
                     void *dcache_mem);
/* The reset exception: PC 0xBFC00000, EPC the PC it interrupted, kernel
 * mode, interrupts off, BEV, SwC 0, TS 0, Random 63; the rest kept
 */
void mips_reset(mips_t *m);
/* Runs until clk reaches `until` (or mips_end_run()); returns the
 * instructions run
 */
uint64_t mips_run(mips_t *m, uint64_t until);
/* From a bus callback: mips_run() returns after the instruction under way.
 * (until is the clock now, not 0: what's left of a slice stays a small
 * difference) */
static inline void mips_end_run(mips_t *m)
{
    m->until = m->clk;
    m->chain_end = (uint32_t)m->clk;
}
/* From a bus callback: the slice ends at t if that's sooner (a device's
 * event) */
static inline void mips_lower_until(mips_t *m, uint64_t t)
{
    if (t < m->until) {
        m->until = t;
        if ((int32_t)((uint32_t)t - m->chain_end) < 0) {
            m->chain_end = (uint32_t)t;
        }
    }
}
/* One instruction (or the exception it, or an interrupt, makes) */
void mips_step(mips_t *m);

/* The translating core (docs/jit-design-2026-12-06.md), in builds with
 * MIPS_JIT: blocks of MIPS code translated into RISC-V (run by the host
 * through test/rvsim.c, by the Tab5 itself) in an arena of code memory the
 * CPU can run, its bookkeeping in mips_jit_state_bytes() of memory. The
 * machine tells it when memory changes behind the CPU: DMA into memory
 * (mips_jit_invalidate()), a new memory map (mips_jit_flush()); the CPU's
 * own stores it sees itself. Without MIPS_JIT these do nothing
 */
#ifdef MIPS_JIT
uint32_t mips_jit_state_bytes(void);
bool mips_jit_init(mips_t *m, void *state, void *arena, uint32_t arena_bytes);
void mips_jit_invalidate(mips_t *m, uint32_t pa, uint32_t bytes);
void mips_jit_flush(mips_t *m);
/* Its counts (translations, flushes, blocks run, ...) as text */
void mips_jit_report(const mips_t *m, char *buf, int len);
/* The dispatcher's turns by what ended the last one (mips_jit.h's JIT_T_*) as text */
void mips_jit_why(const mips_t *m, char *buf, int len);
/* The loads and stores translated in groups by base register (mips_t's jit_memo) as text */
void mips_jit_groups(const mips_t *m, char *buf, int len);
#else
static inline void mips_jit_invalidate(mips_t *m, uint32_t pa, uint32_t bytes) { (void)m; (void)pa; (void)bytes; }
static inline void mips_jit_flush(mips_t *m) { (void)m; }
#endif

/* The interrupt inputs Int0-5 as a mask (levels; bit n Int n) */
void mips_set_irq(mips_t *m, uint8_t lines);
/* A coprocessor condition input CpCond0-3 (CpCond1 is the FPU's C with an FPU) */
void mips_set_cpcond(mips_t *m, int n, bool level);

static inline uint32_t mips_reg(const mips_t *m, int r) { return m->r[r & 31]; }
void mips_set_reg(mips_t *m, int r, uint32_t v);
#ifdef MIPS_III
static inline uint64_t mips_reg64(const mips_t *m, int r) { return m->r64[r & 31]; }
void mips_set_reg64(mips_t *m, int r, uint64_t v);
#endif
/* CP0 register n as MFC0 reads it, as MTC0 writes it */
uint32_t mips_cp0_read(mips_t *m, int n);
void mips_cp0_write(mips_t *m, int n, uint32_t v);
/* After writing m->tlb[] directly (tests): the recent lookups forgotten */
void mips_tlb_changed(mips_t *m);
/* Random's value now (63 down to 8, one a clock) */
uint32_t mips_random(const mips_t *m);

/* Without side effects (no exception, no bus access but bus.peek, the caches
 * untouched; the TLB's recent lookups may gain the page): the instruction word at va (from the
 * I-cache on a hit, else memory) and its physical address; a load of size
 * bytes at va (a D-cache hit, or uncached plain memory). False where the
 * access would fault, miss the D-cache or reach a device
 */
bool mips_peek_insn(const mips_t *m, uint32_t va, uint32_t *insn, uint32_t *pa);
bool mips_peek_load(const mips_t *m, uint32_t va, int size, uint32_t *value);
/* An instruction as text (LLVM's assembler syntax; branch targets as
 * addresses from pc), into buf; returns buf
 */
char *mips_disasm(uint32_t insn, uint32_t pc, char *buf, int len);
