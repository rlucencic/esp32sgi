#pragma once

/*
 * The translating core's parts (docs/jit-design-2026-12-06.md): the block
 * cache and the dispatcher (mips_jit.c), the translation into RISC-V
 * (mips_jit_rv.c), the calls back into the interpreter's machinery (mips.c's
 * mips_jit_* helpers). Built with MIPS_JIT only.
 */
#include "mips_internal.h"

typedef struct mips_jit mips_jit_t;

#define JIT_MAX_INSNS   32              /* a block's instructions at most */
#define JIT_HASH        16384           /* the block cache's buckets (VA) and the pages' (PA) */
#define JIT_HEAT        16384           /* the heat counters (VA; 16 KB). A counter is cleared when its PC
                                           is translated: until 2026-12-10 it stayed at JIT_HOT, and every
                                           PC sharing it (~5 of IRIX's to 4,096 counters) was translated at
                                           its first run: 4x the translations, the Tab5's arena flushed
                                           every few plays */
#define JIT_HOT         16              /* runs from the interpreter before a PC is translated */
#ifndef JIT_BLOCKS
#define JIT_BLOCKS      24576           /* blocks at most (then everything is dropped; the arena's room
                                           usually runs out first: 2 MB held ~13,000, 2.56 MB ~17,000,
                                           the Tab5's 3.5 MB ~23,000) */
#endif
#if JIT_BLOCKS > 65535
#error "jit_block_t's links are 16 bits"
#endif
#define JIT_PHYS_PAGES  (0x20000000u >> 12)     /* the pages translated code can come from */

/* An exit's record, after its jal to the exit routine */
#define JIT_PC_SET      0xFFFFFFFFu     /* (its first word: the code set m->pc itself) */
#define JIT_DELAY       0x80000000u     /* (its second word's flag: the PC a delay slot, m->npc set by the code) */
#define JIT_LINKABLE    0x40000000u     /* (... the exit can be linked: its slot the 3 words before its jal) */
#define JIT_SLOT_WORD   0x20000000u     /* (... with a third word, its slot's address: a jal of two words) */
#define JIT_JRT         0x10000000u     /* (... a JR's or JALR's whose target the table (jit_jr_t) didn't give:
                                           the dispatcher fills its entry with the block it finds there) */
#define JIT_XPAGE       0x08000000u     /* (... with JIT_LINKABLE: its target on another kuseg page, linked
                                           through a stub that checks the page's mapping, jit_rv_stub()) */
#define JIT_FLIGHT      0x04000000u     /* (... with JIT_LINKABLE: a load left in flight, linked through a stub
                                           that commits it while the target's block is there) */
#define JIT_DONE        0x0000FFFFu     /* (... the instructions completed) */
#define JIT_WHY(w)      ((uint32_t)(w) << 16)   /* (... why an exit leaves for the dispatcher, JIT_W_*: counted there) */
#define JIT_WHY_OF(w)   (((w) >> 16) & 15u)
enum {
    JIT_W_LINKABLE,                     /* (none: a linkable exit, or a JR's through the table) */
    JIT_W_PAGE_J,                       /* a fixed target on another mapped page (kseg2's, or kuseg's without
                                           the stubs, SGI_JITNOXLINK): J or JAL's */
    JIT_W_PAGE_B,                       /* ... a branch's */
    JIT_W_PAGE_F,                       /* ... the next instruction (the block met its page's end) */
    JIT_W_FLIGHT,                       /* a fixed target, a load left in flight (without the stubs, or with a
                                           block-ending COP0 in the slot too) */
    JIT_W_COP0_SLOT,                    /* a fixed target, MTC0 to Status or Cause or RFE in the slot */
    JIT_W_COP0,                         /* out after MTC0 to Status or Cause (a mode, the caches, an interrupt
                                           due) or RFE not in a slot (c0_checked()) */
    JIT_W_JR_FLIGHT,                    /* a JR/JALR not through the table: a load in flight */
    JIT_W_JR_COP0,                      /* ... MTC0 to Status or Cause or RFE in its slot, the mode changed or an
                                           interrupt due */
    JIT_W_JR_OFF,                       /* ... the table off (SGI_JITNOJR) */
    JIT_W_EXC,                          /* an exception (a helper's or the code's) */
    JIT_W_EXACT,                        /* (exact mode) stopped where the interpreter would */
    JIT_W_XMISS,                        /* a stub's target page not mapped as when it was linked */
    JIT_W_N = 16
};
/* The dispatcher's turns by what ended the last one */
enum {
    JIT_T_STEP,                         /* one instruction interpreted: a delay slot, the caches isolated, an interrupt */
    JIT_T_INTERP,                       /* no block at the PC: interpreted to the next jump */
    JIT_T_LDREAD,                       /* the block's first instruction reads a load in flight */
    JIT_T_TIME,                         /* a linked exit: the chain's time ran out */
    JIT_T_UNLINKED,                     /* a linkable exit not linked (yet) */
    JIT_T_JR_TIME,                      /* a JR/JALR through the table: the chain's time ran out */
    JIT_T_JR_MISS,                      /* ... not in the table, or its page not in the TLB's recent lookups */
    JIT_T_WHY,                          /* (then JIT_W_N more: exits by JIT_W_*) */
    JIT_T_N = JIT_T_WHY + JIT_W_N
};
#define JIT_CHAIN       64              /* clocks a chain of linked blocks runs before the dispatcher looks again */
#define JIT_CHAIN_FAR   1024            /* ... from a block where the wait check found no loop (JIT_NO_WAIT)
                                           or in a stretch it would find quiet (mips_wait_quiet()) */
/* (4,096 entries since 2026-12-16, 1,024 before: the host's JR misses
   4.5 -> 2.6 per 1,000 MIPS instructions, the dispatcher's turns 9-12%
   fewer; the address's higher bits mixed into the index took none away) */
#ifndef JIT_JR_BITS
#define JIT_JR_BITS     12
#endif
#define JIT_JR          (1u << JIT_JR_BITS)     /* the indirect jumps' table's entries */
#define JIT_JR_INDEX(va)    (((va) >> 2) & (JIT_JR - 1))

/* An indirect jump's target and its block (the table by JIT_JR_INDEX(),
 * in the arena with the shared routines): taken by a JR's or
 * JALR's end (mips_jit_rv.c's s_rjr) while the target's page maps to pa's
 * (kseg0 and kseg1 in kernel mode by arithmetic, kuseg through the TLB's
 * recent lookups); empty: va and pa 1 */
typedef struct {
    uint32_t va, pa;                    /* (pa: its page) */
    uint32_t entry;
    uint32_t unused;
} jit_jr_t;

/* In a block's reads0: the wait check found no loop starting at it (no
   branch back within MIPS_WAIT_MAX instructions: its code's, so until the
   block goes); the dispatcher's checks there are left out (2026-12-10) */
#define JIT_NO_WAIT 1u

typedef struct jit_block {
    uint32_t va, pa;                    /* its first instruction */
    uint32_t entry;                     /* its code */
    uint32_t reads0;                    /* the registers its first instruction reads (a load in flight),
                                           and r0's bit (never a load's) JIT_NO_WAIT */
    uint16_t hnext, pnext;              /* the bucket's next (VA), the page bucket's (PA): 1 + its index in
                                           blocks, 0 none (20 bytes a block: 18,432 in 360 KB of PSRAM) */
} jit_block_t;

struct mips_jit {
    uint8_t *arena, *end, *top;         /* the code memory, its end, the next block's place */
    uint8_t *code0;                     /* the first block's place (the arena's start) */
    uint8_t *lim;                       /* the end of the room top is in: blocks below the shared
                                           routines first, then above them */
    uint8_t *rt_lo, *rt_hi;             /* the shared routines: the arena's middle, so a call from
                                           any block reaches them in one jal */
    uint32_t enter, exit;               /* the routines: the prologue (a0 m, a1 the block), the exit */
    jit_jr_t *jr;                       /* the indirect jumps' table (JIT_JR entries, among the routines) */
    jit_block_t *blocks;
    int nblocks;
    bool flush_pending;                 /* everything to drop at the next block (a new memory map) */
    uint8_t hot;                        /* runs before translating (JIT_HOT; tests: 0, at once) */
    uint32_t chain, chain_far;          /* a chain's clocks (JIT_CHAIN, JIT_CHAIN_FAR; others to compare) */
    uint8_t max_insns;                  /* a block's instructions at most (JIT_MAX_INSNS; fewer to debug) */
    bool no_branch;                     /* branches left to the interpreter (to debug) */
    bool no_inline;                     /* loads and stores through the helpers, as before their routines (to compare) */
    bool no_jr;                         /* JR and JALR out to the dispatcher, as before the table (to compare) */
    bool no_iso;                        /* the caches isolated or swapped: interpreted, as before blocks for them
                                           (to compare) */
    bool no_memo;                       /* every load and store translates its address, as before a block's
                                           pages by base register (mips_t's jit_memo; to compare) */
    bool no_xlink;                      /* exits to another kuseg page or with a load in flight out to the
                                           dispatcher, as before their stubs (to compare) */
    bool exact;                         /* (to debug) a block leaves where the interpreter would stop: the
                                           slice's end, an interrupt due (mips_jit_stop() after each
                                           instruction) */
    uint16_t hash[JIT_HASH];            /* (the buckets' first blocks, as jit_block_t's links) */
    uint16_t pages[JIT_HASH];
    uint8_t code_bits[JIT_PHYS_PAGES / 8];
    uint8_t heat[JIT_HEAT];
    struct {
        uint32_t translations, flushes, drops, insns, code_bytes, untranslatable, links;
        uint32_t jr_misses, jr_fills;   /* (JR/JALR out to the dispatcher with JIT_JRT, entries filled) */
        uint32_t stubs;                 /* (links through a stub: JIT_XPAGE, JIT_FLIGHT) */
        uint32_t memo_sites, memo_firsts;   /* (loads and stores translated in a group, its first ones: groups()) */
        uint64_t blocks_run, block_insns, interp_insns, interp_steps;
        uint32_t turns[JIT_T_N];        /* (the dispatcher's turns by what ended the last one) */
    } st;
};

/* mips_jit.c: mips_run() with translated blocks (to m->until) */
void mips_jit_run(mips_t *m);

/* mips_jit_rv.c: the shared routines at j->top (false: they don't fit,
 * or mips_t's fields are out of a 12-bit offset's reach) */
bool jit_rv_routines(mips_t *m, mips_jit_t *j);
/* A block from va (physical pa, cached or not) at j->top: its entry, 0 if
 * its first instruction can't be translated or it doesn't fit below
 * j->lim (j->top unchanged then); the registers the first instruction
 * reads in *reads0 */
uint32_t jit_rv_block(mips_t *m, mips_jit_t *j, uint32_t va, uint32_t pa, bool cached, bool iso, uint32_t *reads0);
/* An exit's slot (before its jal; its record's third word with JIT_SLOT_WORD) made a jump to entry, its block's
 * instructions (done) counted on the way; a dropped block's entry made a
 * jump to its pre-header, which leaves for the dispatcher at its PC */
void jit_rv_link(uint32_t slot, uint32_t done, uint32_t entry);
void jit_rv_kill(uint32_t entry);
/* A stub at j->top (0: no room below j->lim) for a link checked at each
 * pass (how: JIT_XPAGE, JIT_FLIGHT): the target page's mapping still va to
 * pa's (else out to the dispatcher at va), the load in flight committed
 * while the block at entry is there (else on to its pre-header, the load
 * still in flight), then on to entry */
uint32_t jit_rv_stub(mips_jit_t *j, uint32_t va, uint32_t pa, uint32_t entry, uint32_t how);
/* The registers an instruction reads (a mask; for a load, its base; for
 * LWL/LWR also rt) */
uint32_t jit_reads(uint32_t w);

/* mips.c: what translated code calls (pcd: the instruction's PC, bit 0 set
 * in a delay slot). Each sets m->pc and m->delay to the instruction and
 * m->exc_taken if it took an exception (m->pc then the vector) */
uint32_t mips_jit_lb(mips_t *m, uint32_t va, uint32_t pcd);
uint32_t mips_jit_lbu(mips_t *m, uint32_t va, uint32_t pcd);
uint32_t mips_jit_lh(mips_t *m, uint32_t va, uint32_t pcd);
uint32_t mips_jit_lhu(mips_t *m, uint32_t va, uint32_t pcd);
uint32_t mips_jit_lw(mips_t *m, uint32_t va, uint32_t pcd);
uint32_t mips_jit_lwl(mips_t *m, uint32_t va, uint32_t pcd, uint32_t rt);
uint32_t mips_jit_lwr(mips_t *m, uint32_t va, uint32_t pcd, uint32_t rt);
uint32_t mips_jit_sb(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd);
uint32_t mips_jit_sh(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd);
uint32_t mips_jit_sw(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd);
uint32_t mips_jit_swl(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd);
uint32_t mips_jit_swr(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd);
/* MFHI/MFLO's interlock with the clock up to date */
uint32_t mips_jit_hilo_wait(mips_t *m);
/* (exact mode) the interpreter would stop after this instruction */
uint32_t mips_jit_stop(mips_t *m);
/* An exception (ADD's overflow) at the instruction */
uint32_t mips_jit_raise(mips_t *m, uint32_t code, uint32_t pcd);
/* A COP0 operation in kernel mode (fn: TLBR, TLBWI, TLBWR, TLBP, RFE), the
 * clock up to date */
void mips_jit_cop0(mips_t *m, uint32_t fn);
/* MTC0 to Status or Cause, and a COP0 operation as mips_jit_cop0(), from a
 * block: nonzero when the dispatcher must take over after it (KUc, IsC or
 * SwC changed; an interrupt due) */
uint32_t mips_jit_c0_sr(mips_t *m, int n, uint32_t v);
uint32_t mips_jit_c0_op(mips_t *m, uint32_t fn);
/* A fetch's physical address without side effects (false: the interpreter
 * takes the exception) */
bool mips_jit_fetch_pa(const mips_t *m, uint32_t va, uint32_t *pa, bool *cached);
/* A store reached physical pa (the interpreter's or translated code's) */
void mips_jit_wrote(mips_t *m, uint32_t pa);
