/*
 * MIPS blocks into RISC-V (mips_jit.h, docs/jit-design-2026-12-06.md, stage
 * 1). Built with MIPS_JIT only.
 *
 * A block: from its first instruction through the next branch or jump and
 * its delay slot, at most JIT_MAX_INSNS, within its 4 KB page; an
 * instruction not translated here ends it before (in a delay slot: before
 * the branch). The registers live in mips_t (s0 points at it); s1 holds a
 * branch's outcome or a jump's target across its delay slot (the slot may
 * call into C). Loads and stores call mips.c's helpers (the interpreter's
 * load() and store(): the segments, the TLB, the D-cache, the bus), with
 * the clock brought up to date first; an exception they take leaves the
 * block at once. LB/LBU/LH/LHU/LW and SB/SH/SW go through routines in the
 * arena's middle first (jit_rv_routines(): every block within a jal's
 * reach of them): a D-cache hit, a miss refilled from the bus's RAM, an
 * uncached load of it, a store into it, without C. A block's loads, or its
 * stores, through one base register are a group (groups()): its first
 * translates the address and keeps the page in mips_t's jit_memo, the
 * later ones in the same run of the block use it while their VPN is the
 * same (s_rload_m, s_rstore_m). In kernel code (kseg0,
 * kseg1) also COP0's MFC0 (a load's delayed write),
 * MTC0, the TLB's operations and RFE (cop0_kind()): what the chain holds
 * from CP0 taken again after one that may change it (the ASID after MTC0
 * to EntryHi and TLBR, KUc after RFE), and out to the dispatcher after
 * MTC0 to Status or Cause or RFE when its call says so (a mode or the
 * caches' state changed, an interrupt due: c0_checked()); RFE outside a
 * JR's slot ends the block.
 *
 * The load delay, as the interpreter has it: a load's value is written at
 * once unless the next instruction in the block reads its register; then it
 * goes into m->ld_reg/ld_val for that instruction (which reads the old
 * value; an exception there commits it, as mips_exception() does) and is
 * committed after it, unless that instruction wrote the register itself
 * (its write wins). A load that is the block's last instruction (a delay
 * slot's) leaves its value in flight for the dispatcher.
 *
 * Time: each instruction one clock, plus an uncached fetch's wait (the bus
 * callback's, measured once); added to m->clk before each call into C and
 * at the block's end (tail(): one shared routine, which also leaves the
 * chain's check in t2). MULT/DIV set hilo_ready as the interpreter does; MFHI/MFLO
 * wait through mips_jit_hilo_wait().
 *
 * An exit: a jump to the shared exit routine with a0 at the record after
 * it: the next PC (JIT_PC_SET: the code set m->pc) and the instructions
 * completed. An exit to a fixed PC may be linked (exit_static()): a slot the
 * dispatcher makes a jump to the target's block (the slot the 12 bytes
 * before the jal: found from the record), taken while the clock is before
 * m->chain_end; s2 counts the linked blocks' instructions (the exit
 * routine leaves them in m->chain_insns). A JR's or JALR's end goes on by
 * the indirect jumps' table (mips_jit.h's jit_jr_t, jr_exit(), s_rjr):
 * the target's block where the entry's VA and physical page are the
 * target's now (kseg0/kseg1 in kernel mode, kuseg through the TLB's recent
 * lookups), under the same chain's check; else out with JIT_JRT, and the
 * dispatcher fills the entry with the block it finds there. Each block has a pre-header
 * before its entry (the jal to the exit and its record) that leaves for the
 * dispatcher at the block's PC: a dropped block's entry jumps there (and
 * the table's entry for it is emptied).
 */
#ifdef MIPS_JIT
#include <stddef.h>
#include <string.h>
#include "mips_jit.h"
#include "rv.h"

#define OP(i)       ((i) >> 26)
#define RS(i)       (((i) >> 21) & 31)
#define RT(i)       (((i) >> 16) & 31)
#define RD(i)       (((i) >> 11) & 31)
#define SA(i)       (((i) >> 6) & 31)
#define FN(i)       ((i) & 63)
#define SIMM(i)     ((int32_t)(int16_t)(i))
#define UIMM(i)     ((i) & 0xFFFFu)

enum { LAT_MULT = 11, LAT_DIV = 35 };              /* (mips.c's) */

static rv_t s_rv;
#define R (&s_rv)

/* mips_t's fields from s0 */
static int32_t o_hi, o_lo, o_pc, o_npc, o_ld_reg, o_ld_val, o_clk, o_hilo, o_exc, o_chain_end, o_chain_insns;
static int32_t o_status, o_entryhi;

/* The loads' and stores' routines in the arena's middle (jit_rv_routines()):
   LB, LBU, LH, LHU, LW; SB, SH, SW (those only with the bus's RAM and a
   D-cache: s_rstore[0] 0 otherwise) */
enum { RL_LB, RL_LBU, RL_LH, RL_LHU, RL_LW, RL_N };
enum { RS_SB, RS_SH, RS_SW, RS_N };
static uint32_t s_rload[RL_N], s_rstore[RS_N];
static uint32_t s_rtail;                                /* (the block's end: the clocks pending, the chain's check) */
static uint32_t s_rjr;                                  /* (a JR's or JALR's end: ... and its target's block from
                                                           the table, jit_jr_t) */
static uint32_t s_rxchk;                                /* (a stub's: its target page's mapping, jit_rv_stub()) */
static uint32_t s_rflight;                              /* (... the load in flight committed) */

/* A block's pages by base register (mips_t's jit_memo, a3 at the group's
   slot from the site): the loads' and stores' routines again for a
   group's first access, which writes the slot ([0]: its VPN, the physical
   address less the virtual one, a store's the bus's RAM's host address
   less it), and for the later ones ([1]), which use it while their VPN is
   the slot's (else as the first). A group: the block's loads, or its
   stores, through one base register, between COP0's instructions (the
   ASID, KUc and the TLB the same) and SWL/SWR (C's stores). Only with the
   bus's RAM, a D-cache and its refills (s_memo) */
static uint32_t s_rload_m[2][RL_N], s_rstore_m[2][RS_N];
static bool s_memo;
static int32_t o_memo;                                  /* (jit_memo from s3) */
#define JIT_MEMO_NONE   0xFFFFFFFFu                     /* (a slot's VPN: none) */

static inline uint32_t addr32(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

static inline bool imm12(int32_t v)
{
    return v >= -2048 && v <= 2047;
}

/* ---- What an instruction is ---- */

enum { K_NO, K_ALU, K_LOAD, K_STORE, K_BRANCH, K_COP0 };

/* COP0's instructions translated (in kernel code only: jit_rv_block()):
 * MFC0, MTC0, the TLB's operations and RFE (IRIX's UTLB refill, its
 * interrupt levels, its exception handler's checks); the others (CFC0,
 * CTC0, BC0F/T) the interpreter's */
enum { C0_NONE, C0_MFC0, C0_MTC0, C0_OP };

static int cop0_kind(uint32_t w)
{
    if (RS(w) == 0) {
        return C0_MFC0;
    }
    if (RS(w) == 4) {
        return C0_MTC0;
    }
    if ((RS(w) & 0x10) && (FN(w) == 0x01 || FN(w) == 0x02 || FN(w) == 0x06 || FN(w) == 0x08 || FN(w) == 0x10)) {
        return C0_OP;
    }
    return C0_NONE;
}

/* MTC0 to Status or Cause and RFE: KUc, the caches' state or an interrupt
 * due may change, which the dispatcher takes (the call's a0 says:
 * mips_jit_c0_sr(), mips_jit_c0_op()); out after it then (a side exit; in
 * a JR's slot the JR's target to the dispatcher), else on (RFE: KUc into
 * s7 first). In another branch's slot its exits aren't linked */
static bool c0_checked(uint32_t w)
{
    int k = cop0_kind(w);
    return (k == C0_MTC0 && (RD(w) == 12 || RD(w) == 13)) || (k == C0_OP && FN(w) == 0x10);
}

static bool is_rfe(uint32_t w)
{
    return cop0_kind(w) == C0_OP && FN(w) == 0x10;
}

static int classify(uint32_t w)
{
    switch (OP(w)) {
    case 0x00:
        switch (FN(w)) {
        case 0x00: case 0x02: case 0x03: case 0x04: case 0x06: case 0x07:
        case 0x10: case 0x11: case 0x12: case 0x13: case 0x18: case 0x19: case 0x1A: case 0x1B:
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
        case 0x2A: case 0x2B:
            return K_ALU;
        case 0x08: case 0x09:
            return K_BRANCH;
        default:
            return K_NO;                                /* (SYSCALL, BREAK, reserved) */
        }
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
        return K_BRANCH;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F:
        return K_ALU;
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26:
        return K_LOAD;
    case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2E:
        return K_STORE;
    case 0x10:
        return cop0_kind(w) != C0_NONE ? K_COP0 : K_NO;
    default:
        return K_NO;                                    /* (the other coprocessors, reserved) */
    }
}

uint32_t jit_reads(uint32_t w)
{
    uint32_t rs = 1u << RS(w), rt = 1u << RT(w);
    switch (OP(w)) {
    case 0x00:
        switch (FN(w)) {
        case 0x00: case 0x02: case 0x03: return rt;
        case 0x08: case 0x09: case 0x11: case 0x13: return rs;
        case 0x10: case 0x12: case 0x0C: case 0x0D: return 0;
        default: return rs | rt;
        }
    case 0x01: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
    case 0x0E: case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x30: case 0x31: case 0x32:
    case 0x33: case 0x38: case 0x39: case 0x3A: case 0x3B:
        return rs;
    case 0x04: case 0x05: case 0x22: case 0x26: case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2E:
        return rs | rt;
    case 0x10: case 0x11: case 0x12: case 0x13:
        return (RS(w) == 4 || RS(w) == 6) ? rt : 0;    /* (MTCz, CTCz) */
    default:
        return 0;
    }
}

/* The register an instruction writes at once (not a load's: delayed) */
static unsigned writes(uint32_t w)
{
    switch (OP(w)) {
    case 0x00:
        switch (FN(w)) {
        case 0x08: case 0x11: case 0x13: case 0x18: case 0x19: case 0x1A: case 0x1B: return 0;
        default: return RD(w);
        }
    case 0x01: return (RT(w) & 0x1E) == 0x10 ? 31 : 0;
    case 0x03: return 31;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: return RT(w);
    default: return 0;
    }
}

/* ---- A block's translation ---- */

typedef struct {
    mips_jit_t *j;
    uint32_t va;
    int n;
    bool ends_branch;
    bool ends_cop0;                                     /* (its last instruction RFE, not in a slot) */
    bool no_link;                                       /* (c0_checked() in a branch's delay slot, not a JR's:
                                                           its exits not linked) */
    bool slot_check;                                    /* (... in a JR's slot: a0 from its call, 0 on through
                                                           the table) */
    bool kernel;                                        /* (kseg0 or kseg1: CP0 usable, cop0_kind()) */
    bool iso;                                           /* (for the caches isolated or swapped: loads and stores
                                                           through the helpers, no JR table) */
    uint32_t w[JIT_MAX_INSNS];
    uint32_t cost;                                      /* clocks an instruction */
    uint32_t pend;                                      /* clocks not yet in m->clk */
    unsigned commit_rt;                                 /* a load's register waiting for the next instruction */
    bool in_flight;                                     /* the block leaves a load in flight (no link then) */
    struct { int label; bool raise, c0; uint32_t code, pcd, done, pend, pc; } stub[2 * JIT_MAX_INSNS];
    int nstub;
    int8_t memo[JIT_MAX_INSNS];                         /* a load's or store's group's slot (-1: none; groups()) */
    bool memo_first[JIT_MAX_INSNS];                     /* (... the group's first) */
} tr_t;

static uint32_t pcd(const tr_t *t, int i)
{
    return (t->va + 4u * (uint32_t)i) | (t->ends_branch && i == t->n - 1 ? 1u : 0u);
}

/* jal/jalr to an absolute address (rd the link) */
static void jal_abs(int rd, uint32_t target)
{
    int32_t off = (int32_t)(target - addr32(R->p));
    if (off >= -(1 << 20) && off < (1 << 20)) {
        rv_word(R, rv_j(off, rd));
    } else {
        int32_t lo = (int32_t)(target << 20) >> 20;
        rv_lui(R, T6, (target - (uint32_t)lo) >> 12);
        rv_jalr(R, rd, T6, lo);
    }
}

static void call(const void *fn)
{
    rv_call(R, addr32(fn));
}

/* m->clk += the clocks pending */
static void sync(tr_t *t)
{
    if (!t->pend) {
        return;
    }
    int done = rv_new_label(R);
    rv_lw(R, T0, o_clk, S0);
    rv_addi(R, T1, T0, (int32_t)t->pend);
    rv_sw(R, T1, o_clk, S0);
    rv_bcc(R, RV_BGEU, T1, T0, done);
    rv_lw(R, T2, o_clk + 4, S0);
    rv_addi(R, T2, T2, 1);
    rv_sw(R, T2, o_clk + 4, S0);
    rv_place(R, done);
    t->pend = 0;
}

static void exit_to(const tr_t *t, uint32_t pc, uint32_t done)
{
    jal_abs(A0, t->j->exit);
    rv_word(R, pc);
    rv_word(R, done);
}

/* An exit to a fixed PC that may be linked (mips_jit.h's JIT_LINKABLE): when
 * the chain may go on (the clock before m->chain_end: t2 from tail(), >= 0
 * when it may not) through its slot, once the dispatcher has made that a
 * jump to the target's block; else, or until then, to the dispatcher.
 * Linked straight where the target's block holds whenever this one runs
 * and no load is left in flight: an unmapped target, or one on this
 * block's page (the same mapping). Through a stub (jit_rv_stub()) one on
 * another kuseg page (xpage(): on while its page maps as when linked;
 * kseg2's not, no code there in IRIX) or with a load in flight (committed
 * there while the target's block is) */
static bool xpage(const tr_t *t, uint32_t pc)
{
    return pc < 0x80000000u && (pc >> 12) != (t->va >> 12);
}

static bool linkable(const tr_t *t, uint32_t pc)
{
    bool unmapped = pc >= 0x80000000u && pc < 0xC0000000u;
    if (t->no_link || (t->j->no_xlink && (t->in_flight || xpage(t, pc)))) {
        return false;
    }
    return unmapped || (pc >> 12) == (t->va >> 12) || xpage(t, pc);
}

static void exit_static(tr_t *t, uint32_t pc, uint32_t done, uint32_t page_why)
{
    if (!linkable(t, pc)) {
        exit_to(t, pc, done | JIT_WHY(t->in_flight ? JIT_W_FLIGHT : t->no_link ? JIT_W_COP0_SLOT : page_why));
        return;
    }
    int out = rv_new_label(R);
    rv_bcc(R, RV_BGE, T2, X0, out);
    uint32_t slot = addr32(R->p);
    rv_jl(R, out);                                      /* (the slot: jit_rv_link() makes it the jump) */
    rv_word(R, RV_NOP);
    rv_word(R, RV_NOP);
    rv_place(R, out);
    int32_t off = (int32_t)(t->j->exit - addr32(R->p));
    bool near = off >= -(1 << 20) && off < (1 << 20);   /* (one jal: the slot is the record less 16) */
    jal_abs(A0, t->j->exit);
    rv_word(R, pc);
    rv_word(R, done | JIT_LINKABLE | (near ? 0 : JIT_SLOT_WORD) | (xpage(t, pc) ? JIT_XPAGE : 0) |
               (t->in_flight ? JIT_FLIGHT : 0));
    if (!near) {
        rv_word(R, slot);
    }
}

void jit_rv_link(uint32_t slot, uint32_t done, uint32_t entry)
{
    uint32_t *w = (uint32_t *)(uintptr_t)slot;
    int32_t off = (int32_t)(entry - (slot + 4));
    if (off >= -(1 << 20) && off < (1 << 20)) {
        w[1] = rv_j(off, X0);
    } else {
        int32_t lo = (int32_t)(entry << 20) >> 20;
        w[1] = ((entry - (uint32_t)lo) & 0xFFFFF000u) | (uint32_t)T6 << 7 | 0x37;     /* lui t6 */
        w[2] = rv_i(lo, T6, 0, X0, 0x67);                                             /* jalr x0, t6, lo */
    }
    w[0] = rv_i((int32_t)done, S2, 0, S2, 0x13);                                      /* addi s2, s2, done */
}

void jit_rv_kill(uint32_t entry)
{
    uint32_t *e = (uint32_t *)(uintptr_t)entry;         /* (to the pre-header: a jal a0 then the record, or the
                                                           far form, lui and jalr a0) */
    *e = rv_j((e[-3] & 0xFFF) == (0x6Fu | (uint32_t)A0 << 7) ? -12 : -16, X0);
}

uint32_t jit_rv_stub(mips_jit_t *j, uint32_t va, uint32_t pa, uint32_t entry, uint32_t how)
{
    R->start = R->p = (uint32_t *)j->top;
    R->end = (uint32_t *)j->lim;
    R->full = false;
    R->nlabels = R->nfixups = 0;
    uint32_t at = addr32(R->p);
    if (how & JIT_XPAGE) {                              /* (s_rxchk: on past the record) */
        jal_abs(T3, s_rxchk);
        rv_word(R, va);
        rv_word(R, pa & ~0xFFFu);
    }
    if (how & JIT_FLIGHT) {                             /* (s_rflight: on to entry itself) */
        jal_abs(T3, s_rflight);
        rv_word(R, entry);
        rv_word(R, *(const uint32_t *)(uintptr_t)entry);    /* (its first word: a drop makes it a jump back) */
    } else {
        jal_abs(X0, entry);
    }
    if (R->full) {
        return 0;
    }
    j->top = (uint8_t *)R->p;
    return at;
}

/* A MIPS register into x (r0: x0 itself) */
static int get(int x, unsigned r)
{
    if (!r) {
        return X0;
    }
    rv_lw(R, x, 4 * (int32_t)r, S0);
    return x;
}

static void put(unsigned r, int x)
{
    if (r) {
        rv_sw(R, x, 4 * (int32_t)r, S0);
    }
}

/* rd = rs + imm */
static void addimm(int rd, int rs, int32_t imm)
{
    if (imm12(imm)) {
        rv_addi(R, rd, rs, imm);
    } else {
        rv_li(R, T5, (uint32_t)imm);
        rv_add(R, rd, rs, T5);
    }
}

/* A stub out of line: an exception's exit after a helper took it (raise
   false), or the exception raised there (ADD's overflow) */
static int stub(tr_t *t, int i, bool raise, uint32_t code)
{
    int l = rv_new_label(R);
    if (t->nstub < (int)(sizeof(t->stub) / sizeof(t->stub[0]))) {
        t->stub[t->nstub].label = l;
        t->stub[t->nstub].raise = raise;
        t->stub[t->nstub].c0 = false;
        t->stub[t->nstub].code = code;
        t->stub[t->nstub].pcd = pcd(t, i);
        t->stub[t->nstub].done = (uint32_t)i;
        t->stub[t->nstub].pend = t->pend;
        t->nstub++;
    } else {
        R->full = true;
    }
    return l;
}

/* A side exit after instruction i (MTC0 to Status: c0_checked()) to the
   next, the clocks pending then added */
static int c0_stub(tr_t *t, int i)
{
    int l = stub(t, i, false, 0);
    if (t->nstub && t->stub[t->nstub - 1].label == l) {
        t->stub[t->nstub - 1].c0 = true;
        t->stub[t->nstub - 1].done = (uint32_t)i + 1;
        t->stub[t->nstub - 1].pc = t->va + 4u * (uint32_t)(i + 1);
    }
    return l;
}

/* After a helper: its exception leaves the block */
static void check_exc(tr_t *t, int i)
{
    rv_lbu(R, T0, o_exc, S0);
    rv_bnez(R, T0, stub(t, i, false, 0));
}

/* hilo_ready = clk + lat (the clock up to date) */
static void hilo_set(tr_t *t, int32_t lat)
{
    sync(t);
    rv_lw(R, T3, o_clk, S0);
    rv_lw(R, T4, o_clk + 4, S0);
    rv_addi(R, T5, T3, lat);
    rv_sltu(R, T6, T5, T3);
    rv_add(R, T4, T4, T6);
    rv_sw(R, T5, o_hilo, S0);
    rv_sw(R, T4, o_hilo + 4, S0);
}

/* A load waiting on this instruction (not a load): committed, unless this
   instruction wrote its register */
static void commit_after(tr_t *t, uint32_t w)
{
    unsigned rt = t->commit_rt;
    if (!rt) {
        return;
    }
    t->commit_rt = 0;
    if (writes(w) != rt) {
        rv_lw(R, T0, o_ld_val, S0);
        rv_sw(R, T0, 4 * (int32_t)rt, S0);
    }
    rv_sb(R, X0, o_ld_reg, S0);
}

static void overflow_check(tr_t *t, int i, int a, int b, int s, bool sub)
{
    rv_xor(R, T3, a, b);
    if (!sub) {
        rv_xori(R, T3, T3, -1);
    }
    rv_xor(R, T4, a, s);
    rv_and(R, T3, T3, T4);
    rv_bcc(R, RV_BLT, T3, X0, stub(t, i, true, MIPS_EXC_OV));
}

static void alu(tr_t *t, int i)
{
    uint32_t w = t->w[i];
    unsigned rs = RS(w), rt = RT(w), rd = RD(w);
    int a, b;
    switch (OP(w)) {
    case 0x00:
        switch (FN(w)) {
        case 0x00: case 0x02: case 0x03:                /* SLL, SRL, SRA */
            if (!rd) {
                return;                                 /* (NOP) */
            }
            b = get(T1, rt);
            if (!SA(w)) {
                put(rd, b);
                return;
            }
            if (FN(w) == 0x00) {
                rv_slli(R, T0, b, (int)SA(w));
            } else if (FN(w) == 0x02) {
                rv_srli(R, T0, b, (int)SA(w));
            } else {
                rv_srai(R, T0, b, (int)SA(w));
            }
            put(rd, T0);
            return;
        case 0x04: case 0x06: case 0x07:                /* SLLV, SRLV, SRAV */
            if (!rd) {
                return;
            }
            a = get(T0, rs);
            b = get(T1, rt);
            if (FN(w) == 0x04) {
                rv_sll(R, T0, b, a);
            } else if (FN(w) == 0x06) {
                rv_srl(R, T0, b, a);
            } else {
                rv_sra(R, T0, b, a);
            }
            put(rd, T0);
            return;
        case 0x10: case 0x12:                           /* MFHI, MFLO */
            sync(t);
            rv_mv(R, A0, S0);
            call((const void *)mips_jit_hilo_wait);
            if (rd) {
                rv_lw(R, T0, FN(w) == 0x10 ? o_hi : o_lo, S0);
                put(rd, T0);
            }
            return;
        case 0x11: case 0x13:                           /* MTHI, MTLO */
            a = get(T0, rs);
            rv_sw(R, a, FN(w) == 0x11 ? o_hi : o_lo, S0);
            return;
        case 0x18: case 0x19:                           /* MULT, MULTU */
            a = get(T0, rs);
            b = get(T1, rt);
            rv_mul(R, T2, a, b);
            if (FN(w) == 0x18) {
                rv_mulh(R, T3, a, b);
            } else {
                rv_mulhu(R, T3, a, b);
            }
            rv_sw(R, T2, o_lo, S0);
            rv_sw(R, T3, o_hi, S0);
            hilo_set(t, LAT_MULT);
            return;
        case 0x1A: case 0x1B:                           /* DIV, DIVU: by zero and 0x80000000 / -1 as mips.c */
            a = get(T0, rs);
            b = get(T1, rt);
            if (FN(w) == 0x1A) {
                rv_div(R, T2, a, b);
                rv_rem(R, T3, a, b);
                int ok = rv_new_label(R);
                rv_bnez(R, b, ok);                      /* (by zero: LO 1 for a negative dividend, else -1) */
                rv_slt(R, T4, a, X0);
                rv_slli(R, T4, T4, 1);
                rv_addi(R, T2, T4, -1);
                rv_place(R, ok);
            } else {
                rv_divu(R, T2, a, b);
                rv_remu(R, T3, a, b);
            }
            rv_sw(R, T2, o_lo, S0);
            rv_sw(R, T3, o_hi, S0);
            hilo_set(t, LAT_DIV);
            return;
        case 0x20: case 0x22:                           /* ADD, SUB: overflow traps */
            a = get(T0, rs);
            b = get(T1, rt);
            if (FN(w) == 0x20) {
                rv_add(R, T2, a, b);
            } else {
                rv_sub(R, T2, a, b);
            }
            overflow_check(t, i, a, b, T2, FN(w) == 0x22);
            put(rd, T2);
            return;
        default:                                        /* ADDU ... SLTU */
            if (!rd) {
                return;
            }
            a = get(T0, rs);
            b = get(T1, rt);
            switch (FN(w)) {
            case 0x21: rv_add(R, T0, a, b); break;
            case 0x23: rv_sub(R, T0, a, b); break;
            case 0x24: rv_and(R, T0, a, b); break;
            case 0x25: rv_or(R, T0, a, b); break;
            case 0x26: rv_xor(R, T0, a, b); break;
            case 0x27: rv_or(R, T0, a, b); rv_xori(R, T0, T0, -1); break;
            case 0x2A: rv_slt(R, T0, a, b); break;
            case 0x2B: rv_sltu(R, T0, a, b); break;
            }
            put(rd, T0);
            return;
        }
    case 0x08:                                          /* ADDI: overflow traps */
        a = get(T0, rs);
        rv_li(R, T1, (uint32_t)SIMM(w));
        rv_add(R, T2, a, T1);
        overflow_check(t, i, a, T1, T2, false);
        put(rt, T2);
        return;
    case 0x0F:                                          /* LUI */
        if (rt) {
            rv_li(R, T0, UIMM(w) << 16);
            put(rt, T0);
        }
        return;
    default:                                            /* ADDIU, SLTI, SLTIU, ANDI, ORI, XORI */
        if (!rt) {
            return;
        }
        a = get(T0, rs);
        switch (OP(w)) {
        case 0x09:
            addimm(T0, a, SIMM(w));
            break;
        case 0x0A: case 0x0B:
            if (imm12(SIMM(w))) {
                if (OP(w) == 0x0A) {
                    rv_slti(R, T0, a, SIMM(w));
                } else {
                    rv_sltiu(R, T0, a, SIMM(w));        /* (both sign-extend the immediate) */
                }
            } else {
                rv_li(R, T1, (uint32_t)SIMM(w));
                if (OP(w) == 0x0A) {
                    rv_slt(R, T0, a, T1);
                } else {
                    rv_sltu(R, T0, a, T1);
                }
            }
            break;
        default: {
            uint32_t u = UIMM(w);
            int src = T1;
            if (u < 2048) {
                src = -1;
            } else {
                rv_li(R, T1, u);
            }
            if (OP(w) == 0x0C) {
                if (src < 0) rv_andi(R, T0, a, (int32_t)u); else rv_and(R, T0, a, T1);
            } else if (OP(w) == 0x0D) {
                if (src < 0) rv_ori(R, T0, a, (int32_t)u); else rv_or(R, T0, a, T1);
            } else {
                if (src < 0) rv_xori(R, T0, a, (int32_t)u); else rv_xor(R, T0, a, T1);
            }
            break;
        }
        }
        put(rt, T0);
        return;
    }
}

/* A load or store through a routine (LB, LBU, LH, LHU, LW; SB, SH, SW) */
static bool routine_access(const tr_t *t, uint32_t w)
{
    if (t->j->no_inline || t->iso) {
        return false;
    }
    switch (OP(w)) {
    case 0x20: case 0x21: case 0x23: case 0x24: case 0x25:
        return true;
    case 0x28: case 0x29: case 0x2B:
        return s_rstore[0] != 0;
    default:
        return false;
    }
}

/* The block's groups (s_rload_m, s_rstore_m): its loads, or its stores,
   through one base register, from the first until a COP0 instruction or
   SWL/SWR; those of two or more get a slot, in order, while there are
   slots (MIPS_JIT_MEMO). A base register written in between stays in the
   group: the later ones compare their VPN with the slot's anyway */
static void groups(tr_t *t)
{
    int open[64], first[JIT_MAX_INSNS], count[JIT_MAX_INSNS], of[JIT_MAX_INSNS], ng = 0;
    for (int i = 0; i < t->n; i++) {
        t->memo[i] = -1;
        t->memo_first[i] = false;
        of[i] = -1;
    }
    if (!s_memo || t->j->no_memo) {
        return;
    }
    for (int r = 0; r < 64; r++) {
        open[r] = -1;
    }
    for (int i = 0; i < t->n; i++) {
        uint32_t w = t->w[i];
        int c = (t->ends_branch && i == t->n - 2) ? K_BRANCH : classify(w);
        if (c == K_COP0 || OP(w) == 0x2A || OP(w) == 0x2E) {
            for (int r = 0; r < 64; r++) {
                open[r] = -1;
            }
            continue;
        }
        if ((c != K_LOAD && c != K_STORE) || !routine_access(t, w)) {
            continue;
        }
        int key = (int)RS(w) * 2 + (c == K_STORE);
        if (open[key] < 0) {
            open[key] = ng;
            first[ng] = i;
            count[ng] = 0;
            ng++;
        }
        of[i] = open[key];
        count[of[i]]++;
    }
    int slot[JIT_MAX_INSNS], ns = 0;
    for (int g = 0; g < ng; g++) {
        slot[g] = count[g] >= 2 && ns < MIPS_JIT_MEMO ? ns++ : -1;
    }
    for (int i = 0; i < t->n; i++) {
        if (of[i] >= 0 && slot[of[i]] >= 0) {
            t->memo[i] = (int8_t)slot[of[i]];
            t->memo_first[i] = first[of[i]] == i;
        }
    }
}

static void load_result(tr_t *t, int i, unsigned rt);

static void load(tr_t *t, int i)
{
    uint32_t w = t->w[i];
    unsigned rs = RS(w), rt = RT(w);
    if (OP(w) != 0x22 && OP(w) != 0x26 && !t->j->no_inline && !t->iso) {
        /* LB, LBU, LH, LHU, LW: their routine (a hit in the D-cache there, else
           the helper with the clock up to date), the site's record after the
           call: the PC (and the delay slot), the clocks pending and the
           instructions before */
        int a = get(A1, rs);
        addimm(A1, a, SIMM(w));
        int k = OP(w) == 0x20 ? RL_LB : OP(w) == 0x24 ? RL_LBU : OP(w) == 0x21 ? RL_LH : OP(w) == 0x25 ? RL_LHU : RL_LW;
        uint32_t fn = s_rload[k];
        if (t->memo[i] >= 0) {                          /* (its group's slot in a3) */
            rv_addi(R, A3, S3, o_memo + 16 * t->memo[i]);
            fn = s_rload_m[t->memo_first[i] ? 0 : 1][k];
            t->j->st.memo_sites++;
            t->j->st.memo_firsts += t->memo_first[i];
        }
        jal_abs(RA, fn);
        rv_word(R, pcd(t, i));
        rv_word(R, t->pend | (uint32_t)i << 16);
        goto placed;
    }
    sync(t);
    int a = get(A1, rs);
    addimm(A1, a, SIMM(w));
    rv_li(R, A2, pcd(t, i));
    const void *fn;
    switch (OP(w)) {
    case 0x20: fn = (const void *)mips_jit_lb; break;
    case 0x21: fn = (const void *)mips_jit_lh; break;
    case 0x22: fn = (const void *)mips_jit_lwl; break;
    case 0x23: fn = (const void *)mips_jit_lw; break;
    case 0x24: fn = (const void *)mips_jit_lbu; break;
    case 0x25: fn = (const void *)mips_jit_lhu; break;
    default: fn = (const void *)mips_jit_lwr; break;
    }
    if (OP(w) == 0x22 || OP(w) == 0x26) {
        rv_li(R, A3, rt);
    }
    rv_mv(R, A0, S0);
    call(fn);
    check_exc(t, i);
placed:
    load_result(t, i, rt);
}

/* A load's value (a0) into rt after the next instruction, as mips.c's
 * delayed() (MFC0's too) */
static void load_result(tr_t *t, int i, unsigned rt)
{
    if (t->commit_rt) {                                 /* (a load before this one: its value goes in first) */
        rv_lw(R, T0, o_ld_val, S0);
        rv_sw(R, T0, 4 * (int32_t)t->commit_rt, S0);
        rv_sb(R, X0, o_ld_reg, S0);
        t->commit_rt = 0;
    }
    if (!rt) {
        return;
    }
    if (i + 1 >= t->n || (jit_reads(t->w[i + 1]) & (1u << rt))) {
        rv_sw(R, A0, o_ld_val, S0);                     /* (in flight: for the next instruction, or the dispatcher) */
        rv_li(R, T1, rt);
        rv_sb(R, T1, o_ld_reg, S0);
        if (i + 1 < t->n) {
            t->commit_rt = rt;
        } else {
            t->in_flight = true;
        }
    } else {
        rv_sw(R, A0, 4 * (int32_t)rt, S0);
    }
}

static void store(tr_t *t, int i)
{
    uint32_t w = t->w[i];
    unsigned rs = RS(w), rt = RT(w);
    if (OP(w) != 0x2A && OP(w) != 0x2E && s_rstore[0] && !t->j->no_inline && !t->iso) {
        /* SB, SH, SW: their routine (RAM through the D-cache there, else the
           helper with the clock up to date), the site's record after the
           call as a load's */
        int a = get(A1, rs);
        addimm(A1, a, SIMM(w));
        if (rt) {
            rv_lw(R, A2, 4 * (int32_t)rt, S0);
        } else {
            rv_mv(R, A2, X0);
        }
        int k = OP(w) == 0x28 ? RS_SB : OP(w) == 0x29 ? RS_SH : RS_SW;
        uint32_t fn = s_rstore[k];
        if (t->memo[i] >= 0) {                          /* (its group's slot in a3) */
            rv_addi(R, A3, S3, o_memo + 16 * t->memo[i]);
            fn = s_rstore_m[t->memo_first[i] ? 0 : 1][k];
            t->j->st.memo_sites++;
            t->j->st.memo_firsts += t->memo_first[i];
        }
        jal_abs(RA, fn);
        rv_word(R, pcd(t, i));
        rv_word(R, t->pend | (uint32_t)i << 16);
        return;
    }
    sync(t);
    int a = get(A1, rs);
    addimm(A1, a, SIMM(w));
    if (rt) {
        rv_lw(R, A2, 4 * (int32_t)rt, S0);
    } else {
        rv_mv(R, A2, X0);
    }
    rv_li(R, A3, pcd(t, i));
    rv_mv(R, A0, S0);
    switch (OP(w)) {
    case 0x28: call((const void *)mips_jit_sb); break;
    case 0x29: call((const void *)mips_jit_sh); break;
    case 0x2A: call((const void *)mips_jit_swl); break;
    case 0x2B: call((const void *)mips_jit_sw); break;
    default: call((const void *)mips_jit_swr); break;
    }
    check_exc(t, i);
}

/* The ASID into s6 again, as the prologue (EntryHi written: MTC0, TLBR) */
static void asid_again(void)
{
    rv_lw(R, T0, o_entryhi, S0);
    rv_slli(R, T0, T0, 20);
    rv_srli(R, T0, T0, 26);
    rv_slli(R, S6, T0, 6);
}

/* MFC0 (into rt after the next instruction, as a load), MTC0, the TLB's
   operations, RFE */
static void cop0(tr_t *t, int i)
{
    uint32_t w = t->w[i];
    switch (cop0_kind(w)) {
    case C0_MFC0: {
        int32_t off = -1;
        switch (RD(w)) {
        case 0: off = (int32_t)offsetof(mips_t, index); break;
        case 2: off = (int32_t)offsetof(mips_t, entrylo); break;
        case 4: off = (int32_t)offsetof(mips_t, context); break;
        case 8: off = (int32_t)offsetof(mips_t, badvaddr); break;
        case 10: off = (int32_t)offsetof(mips_t, entryhi); break;
        case 12: off = (int32_t)offsetof(mips_t, status); break;
        case 14: off = (int32_t)offsetof(mips_t, epc); break;
        default: break;
        }
        if (off >= 0 && imm12(off)) {
            rv_lw(R, A0, off, S0);
        } else {                                        /* (Random: the clock's; Cause: the lines') */
            sync(t);
            rv_mv(R, A0, S0);
            rv_li(R, A1, RD(w));
            call((const void *)mips_cp0_read);
        }
        load_result(t, i, RT(w));
        return;
    }
    case C0_MTC0: {
        int a = get(A2, RT(w));
        if (a != A2) {
            rv_mv(R, A2, a);
        }
        rv_li(R, A1, RD(w));
        rv_mv(R, A0, S0);
        call(RD(w) == 12 || RD(w) == 13 ? (const void *)mips_jit_c0_sr : (const void *)mips_cp0_write);
        if (RD(w) == 10) {
            asid_again();
        }
        return;
    }
    default:
        sync(t);                                        /* (TLBWR: Random from the clock) */
        rv_mv(R, A0, S0);
        rv_li(R, A1, FN(w));
        call((const void *)mips_jit_c0_op);
        if (FN(w) == 0x01) {
            asid_again();                               /* (TLBR: EntryHi's from the entry) */
        } else if (FN(w) == 0x10) {
            rv_lw(R, T0, o_status, S0);                 /* (RFE: KUc into s7, as the prologue; a0 kept) */
            rv_andi(R, S7, T0, (int32_t)MIPS_SR_KUC);
        }
        return;
    }
}

/* A branch's outcome (1 taken) or a jump's target into s1, its link
   written */
static void branch(tr_t *t, int i)
{
    uint32_t w = t->w[i], pc = t->va + 4u * (uint32_t)i;
    unsigned rs = RS(w), rt = RT(w);
    int a, b;
    switch (OP(w)) {
    case 0x00:                                          /* JR, JALR (the target read before the link) */
        a = get(T0, rs);
        rv_mv(R, S1, a);
        if (FN(w) == 0x09 && RD(w)) {
            rv_li(R, T1, pc + 8);
            put(RD(w), T1);
        }
        return;
    case 0x01:                                          /* BLTZ, BGEZ, BLTZAL, BGEZAL (rt as mips.c has it) */
        a = get(T0, rs);
        rv_srli(R, S1, a, 31);
        if (rt & 1) {
            rv_xori(R, S1, S1, 1);
        }
        if ((rt & 0x1E) == 0x10) {
            rv_li(R, T1, pc + 8);
            put(31, T1);
        }
        return;
    case 0x02:                                          /* J */
        return;
    case 0x03:                                          /* JAL */
        rv_li(R, T1, pc + 8);
        put(31, T1);
        return;
    case 0x04: case 0x05:                               /* BEQ, BNE */
        a = get(T0, rs);
        b = get(T1, rt);
        rv_xor(R, S1, a, b);
        if (OP(w) == 0x04) {
            rv_sltiu(R, S1, S1, 1);
        } else {
            rv_sltu(R, S1, X0, S1);
        }
        return;
    case 0x06:                                          /* BLEZ */
        a = get(T0, rs);
        rv_slti(R, S1, a, 1);
        return;
    default:                                            /* BGTZ */
        a = get(T0, rs);
        rv_slt(R, S1, X0, a);
        return;
    }
}

/* The block's end before its exits: the clocks pending added to m->clk and
 * the chain's check in t2 (exit_static()) by the shared routine, one call
 * (a JR's exit needs no check: nothing if no clocks are pending) */
static void tail(tr_t *t, bool check)
{
    if (!t->pend && !check) {
        return;
    }
    if (imm12((int32_t)t->pend)) {
        rv_addi(R, T1, X0, (int32_t)t->pend);
    } else {
        rv_li(R, T1, t->pend);
    }
    jal_abs(RA, s_rtail);
    t->pend = 0;
}

/* A JR's or JALR's end through the table (s_rjr: the clocks pending, the
 * chain's check, the target's block if the table has it for the target's
 * page, else out with m->pc set and JIT_JRT for the dispatcher to fill the
 * entry). Not with a load in flight (the dispatcher's to commit); after
 * MTC0 to Status or RFE in the slot only when its call allowed (a0 0: the
 * block's end), in the mode RFE left (s7 taken again) */
static void jr_exit(tr_t *t)
{
    if (imm12((int32_t)t->pend)) {
        rv_addi(R, T1, X0, (int32_t)t->pend);
    } else {
        rv_li(R, T1, t->pend);
    }
    t->pend = 0;
    jal_abs(RA, s_rjr);
    rv_word(R, JIT_PC_SET);
    rv_word(R, (uint32_t)t->n | JIT_JRT);
}

static void branch_exits(tr_t *t)
{
    int i = t->n - 2;
    uint32_t w = t->w[i], pc = t->va + 4u * (uint32_t)i, done = (uint32_t)t->n;
    switch (OP(w)) {
    case 0x00:
        rv_sw(R, S1, o_pc, S0);
        exit_to(t, JIT_PC_SET, done | JIT_WHY(t->in_flight ? JIT_W_JR_FLIGHT : t->no_link || t->slot_check ? JIT_W_JR_COP0
                                                                                                  : JIT_W_JR_OFF));
        return;
    case 0x02: case 0x03:
        exit_static(t, ((pc + 4) & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2), done, JIT_W_PAGE_J);
        return;
    default: {
        int taken = rv_new_label(R);
        rv_bnez(R, S1, taken);
        exit_static(t, pc + 8, done, JIT_W_PAGE_B);
        rv_place(R, taken);
        exit_static(t, pc + 4 + ((uint32_t)SIMM(w) << 2), done, JIT_W_PAGE_B);
        return;
    }
    }
}

/* (exact mode) after instruction i: out if the interpreter would stop
   there; before a delay slot (i the branch) with the slot as the PC and the
   branch's outcome in m->npc */
static void exact_stop(tr_t *t, int i)
{
    sync(t);
    rv_mv(R, A0, S0);
    call((const void *)mips_jit_stop);
    int go = rv_new_label(R);
    rv_beqz(R, A0, go);
    uint32_t pc = t->va + 4u * (uint32_t)i;
    if (t->ends_branch && i == t->n - 2) {
        uint32_t w = t->w[i];
        if (OP(w) == 0x00) {
            rv_sw(R, S1, o_npc, S0);
        } else if (OP(w) == 0x02 || OP(w) == 0x03) {
            rv_li(R, T0, ((pc + 4) & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2));
            rv_sw(R, T0, o_npc, S0);
        } else {
            int nt = rv_new_label(R);
            rv_li(R, T0, pc + 8);
            rv_beqz(R, S1, nt);
            rv_li(R, T0, pc + 4 + ((uint32_t)SIMM(w) << 2));
            rv_place(R, nt);
            rv_sw(R, T0, o_npc, S0);
        }
        exit_to(t, pc + 4, (uint32_t)(i + 1) | JIT_DELAY | JIT_WHY(JIT_W_EXACT));
    } else {
        exit_to(t, pc + 4, (uint32_t)(i + 1) | JIT_WHY(JIT_W_EXACT));
    }
    rv_place(R, go);
}

uint32_t jit_rv_block(mips_t *m, mips_jit_t *j, uint32_t va, uint32_t pa, bool cached, bool iso, uint32_t *reads0)
{
    static tr_t T;
    tr_t *t = &T;
    memset(t, 0, sizeof(*t));
    t->j = j;
    t->va = va;
    int max = (int)((4096 - (pa & 0xFFFu)) / 4);
    if (max > j->max_insns) {
        max = j->max_insns;
    }
    /* its words read as far as it goes (a word the bus can't give ends it) */
    t->kernel = va >= 0x80000000u && va < 0xC0000000u;
    t->iso = iso;
    for (int k = 0; k < max && !m->bus.peek(m->bus.ctx, pa + 4u * (uint32_t)k, &t->w[k]); k++) {
        int c = classify(t->w[k]);
        if (c == K_COP0 && !t->kernel) {
            c = K_NO;
        }
        if (c == K_NO || (c == K_BRANCH && j->no_branch)) {
            break;
        }
        if (c == K_BRANCH) {
            int c2 = K_NO;
            if (k + 1 < max && !m->bus.peek(m->bus.ctx, pa + 4u * (uint32_t)(k + 1), &t->w[k + 1])) {
                c2 = classify(t->w[k + 1]);
            }
            if (c2 == K_COP0 && !t->kernel) {
                c2 = K_NO;
            }
            if (c2 != K_NO && c2 != K_BRANCH) {
                t->n = k + 2;
                t->ends_branch = true;
                bool chk = c2 == K_COP0 && c0_checked(t->w[k + 1]);
                if (OP(t->w[k]) == 0x00) {
                    t->slot_check = chk;                /* (JR, JALR: on through the table when its call allows) */
                } else {
                    t->no_link = chk;
                }
            }
            break;
        }
        t->n = k + 1;
        if (c == K_COP0 && is_rfe(t->w[k])) {
            t->ends_cop0 = true;                        /* (out after it) */
            break;
        }
    }
    if (!t->n) {
        return 0;
    }
    /* an uncached fetch's wait: what the machine's fetch adds (plain memory:
       no other side effect) */
    t->cost = 1;
    if (!cached || !m->icur->w) {
        uint64_t c0 = m->clk;
        uint32_t x;
        m->bus.fetch(m->bus.ctx, pa, &x);
        t->cost += (uint32_t)(m->clk - c0);
        m->clk = c0;
    }
    groups(t);
    R->start = R->p = (uint32_t *)j->top;
    R->end = (uint32_t *)j->lim;
    R->full = false;
    R->nlabels = R->nfixups = 0;
    /* the pre-header: out to the dispatcher at va, what a dropped block's
       entry jumps to (jit_rv_kill()) */
    jal_abs(A0, j->exit);                               /* (one word, or lui and jalr: jit_rv_kill() tells) */
    rv_word(R, va);
    rv_word(R, 0);
    uint32_t entry = addr32(R->p);
    for (int i = 0; i < t->n; i++) {
        uint32_t w = t->w[i];
        t->pend += t->cost;
        if (t->ends_branch && i == t->n - 2) {
            branch(t, i);
            commit_after(t, w);
        } else {
            switch (classify(w)) {
            case K_LOAD:
                load(t, i);
                break;
            case K_COP0:
                cop0(t, i);
                if (cop0_kind(w) != C0_MFC0) {
                    commit_after(t, w);
                }
                if (c0_checked(w) && !(t->ends_branch && i == t->n - 1) && !(t->ends_cop0 && i == t->n - 1)) {
                    rv_bnez(R, A0, c0_stub(t, i));      /* (out after it: the dispatcher's) */
                }
                break;
            case K_STORE:
                store(t, i);
                commit_after(t, w);
                break;
            default:
                alu(t, i);
                commit_after(t, w);
                break;
            }
        }
        if (j->exact && i < t->n - 1) {
            exact_stop(t, i);
        }
    }
    if (t->ends_branch) {
        uint32_t w = t->w[t->n - 2];
        if (OP(w) == 0x00 && !t->in_flight && !t->no_link && !j->no_jr && !t->iso) {
            if (t->slot_check) {                        /* (the slot's MTC0 to Status or RFE: a0 from its call) */
                int out = rv_new_label(R);
                uint32_t pend = t->pend;
                rv_bnez(R, A0, out);
                jr_exit(t);
                rv_place(R, out);
                t->pend = pend;
                tail(t, false);
                branch_exits(t);
            } else {
                jr_exit(t);                             /* (JR, JALR: through the table) */
            }
        } else {
            tail(t, OP(w) != 0x00);                     /* (... else no linked exit) */
            branch_exits(t);
        }
    } else if (t->ends_cop0) {
        tail(t, false);
        exit_to(t, va + 4u * (uint32_t)t->n, (uint32_t)t->n | JIT_WHY(JIT_W_COP0));
    } else {
        tail(t, linkable(t, va + 4u * (uint32_t)t->n));
        exit_static(t, va + 4u * (uint32_t)t->n, (uint32_t)t->n, JIT_W_PAGE_F);
    }
    for (int s = 0; s < t->nstub; s++) {
        rv_place(R, t->stub[s].label);
        if (t->stub[s].c0) {
            t->pend = t->stub[s].pend;
            sync(t);
            exit_to(t, t->stub[s].pc, t->stub[s].done | JIT_WHY(JIT_W_COP0));
            continue;
        }
        if (t->stub[s].raise) {
            t->pend = t->stub[s].pend;
            sync(t);
            rv_li(R, A1, t->stub[s].code);
            rv_li(R, A2, t->stub[s].pcd);
            rv_mv(R, A0, S0);
            call((const void *)mips_jit_raise);
        }
        exit_to(t, JIT_PC_SET, t->stub[s].done | JIT_WHY(JIT_W_EXC));
    }
    if (R->full || !rv_link(R)) {
        return 0;
    }
    j->top = (uint8_t *)R->p;
    j->st.insns += (uint32_t)t->n;
    *reads0 = jit_reads(t->w[0]);
    return entry;
}

/* (the routines) a1's physical address into t1 for an access through the
   D-cache: kseg0 by arithmetic in kernel mode, kuseg and kseg2 through the
   TLB's recent lookups (s3), valid, cached and, for a store, dirty;
   anything else (kseg1, a miss, user mode outside kuseg) to slow. t0-t2
   used. A store's routine may take uncached addresses too (`uncached` a
   label, else -1): kseg1 in kernel mode and the TLB's uncached pages go
   there with t1 the physical address (t3 used) */
static void emit_translate(int slow, bool store, int32_t o_tlbc_lo, int uncached)
{
    int kseg = rv_new_label(R), tlb = rv_new_label(R), other = rv_new_label(R), done = rv_new_label(R);
    rv_bcc(R, RV_BLT, A1, X0, kseg);
    rv_place(R, tlb);                                   /* (kuseg, kseg2: the recent lookups) */
    rv_srli(R, T0, A1, 12);
    rv_srli(R, T1, A1, 22);
    rv_xor(R, T0, T0, T1);
    rv_andi(R, T0, T0, MIPS_TLB_CACHE - 1);
    rv_slli(R, T0, T0, 2);
    rv_add(R, T0, T0, S3);
    rv_lw(R, T1, 0, T0);
    rv_srli(R, T2, A1, 12);
    rv_slli(R, T2, T2, 12);
    rv_or(R, T2, T2, S6);
    rv_bcc(R, RV_BNE, T1, T2, slow);
    rv_lw(R, T1, o_tlbc_lo, T0);
    rv_andi(R, T2, T1, (int32_t)MIPS_LO_V);
    rv_beqz(R, T2, slow);
    if (store) {
        rv_andi(R, T2, T1, (int32_t)MIPS_LO_D);
        rv_beqz(R, T2, slow);
    }
    rv_slli(R, uncached < 0 ? T2 : T3, T1, 20);         /* (N, bit 11: uncached) */
    if (uncached < 0) {
        rv_bcc(R, RV_BLT, T2, X0, slow);
    }
    rv_srli(R, T1, T1, 12);
    rv_slli(R, T1, T1, 12);
    rv_slli(R, T2, A1, 20);
    rv_srli(R, T2, T2, 20);
    rv_or(R, T1, T1, T2);
    if (uncached >= 0) {
        rv_bcc(R, RV_BLT, T3, X0, uncached);
    }
    rv_jl(R, done);
    rv_place(R, other);                                 /* (kseg1: slow or uncached; kseg2: the lookups) */
    rv_addi(R, T0, T0, -1);
    if (uncached >= 0) {
        rv_slli(R, T1, A1, 3);                          /* (kseg1's physical address; kseg2's from the lookups) */
        rv_srli(R, T1, T1, 3);
        rv_beqz(R, T0, uncached);
    } else {
        rv_beqz(R, T0, slow);
    }
    rv_jl(R, tlb);
    rv_place(R, kseg);                                  /* (kernel mode only; kseg0 here) */
    rv_bnez(R, S7, slow);
    rv_srli(R, T0, A1, 29);
    rv_addi(R, T0, T0, -4);
    rv_bnez(R, T0, other);
    rv_slli(R, T1, A1, 3);
    rv_srli(R, T1, T1, 3);
    rv_place(R, done);
}

/* (the routines) the helper, the site's clocks added to m->clk around the
   call (the site's own sync adds them later): a load's (m, a1, the site's
   PC) or a store's (m, a1, a2, the site's PC); back to the site, or, if it
   took an exception, out to the dispatcher with the instructions before it
   added to s2 */
static void emit_slow(const void *helper, bool store, uint32_t exc_rec, uint32_t exit)
{
    int nc = rv_new_label(R), nb = rv_new_label(R), exc = rv_new_label(R);
    rv_addi(R, SP, SP, -16);
    rv_sw(R, RA, 12, SP);
    rv_lw(R, store ? A3 : A2, 0, RA);
    rv_lw(R, T0, 4, RA);
    rv_sw(R, T0, 8, SP);
    rv_slli(R, T0, T0, 16);
    rv_srli(R, T0, T0, 16);
    rv_lw(R, T1, o_clk, S0);                            /* (clk += the site's clocks) */
    rv_add(R, T2, T1, T0);
    rv_sw(R, T2, o_clk, S0);
    rv_bcc(R, RV_BGEU, T2, T1, nc);
    rv_lw(R, T3, o_clk + 4, S0);
    rv_addi(R, T3, T3, 1);
    rv_sw(R, T3, o_clk + 4, S0);
    rv_place(R, nc);
    rv_mv(R, A0, S0);
    call(helper);
    rv_lbu(R, T0, o_exc, S0);
    rv_bnez(R, T0, exc);
    if (s_memo) {                                       /* (the slots emptied: C may have changed what they hold,
                                                           a new memory map's RAM) */
        rv_li(R, T1, JIT_MEMO_NONE);
        for (int g = 0; g < MIPS_JIT_MEMO; g++) {
            rv_sw(R, T1, o_memo + 16 * g, S3);
        }
    }
    rv_lw(R, T0, 8, SP);                                /* (clk -= them) */
    rv_slli(R, T0, T0, 16);
    rv_srli(R, T0, T0, 16);
    rv_lw(R, T1, o_clk, S0);
    rv_sub(R, T2, T1, T0);
    rv_sw(R, T2, o_clk, S0);
    rv_bcc(R, RV_BGEU, T1, T0, nb);
    rv_lw(R, T3, o_clk + 4, S0);
    rv_addi(R, T3, T3, -1);
    rv_sw(R, T3, o_clk + 4, S0);
    rv_place(R, nb);
    rv_lw(R, RA, 12, SP);
    rv_addi(R, SP, SP, 16);
    rv_jalr(R, X0, RA, 8);
    rv_place(R, exc);                                   /* (the exception taken: its block's instructions, out) */
    rv_lw(R, T0, 8, SP);
    rv_srli(R, T0, T0, 16);
    rv_add(R, S2, S2, T0);
    rv_addi(R, SP, SP, 16);
    rv_li(R, A0, exc_rec);
    jal_abs(X0, exit);
}

/* (the routines) t2 the bus's RAM unit holding t1's physical address (its
   bytes' start); none: to slow. t3 used */
static void emit_ram_unit(const mips_bus_t *bus, int slow)
{
    rv_srli(R, T2, T1, (int)bus->ram_shift);
    if (bus->ram_units < 2048) {
        rv_sltiu(R, T3, T2, (int32_t)bus->ram_units);
        rv_beqz(R, T3, slow);
    } else {
        rv_li(R, T3, bus->ram_units);
        rv_bcc(R, RV_BGEU, T2, T3, slow);
    }
    rv_slli(R, T2, T2, sizeof(void *) == 8 ? 3 : 2);  /* (the host's pointers: their low word, rvsim's addresses) */
    rv_add(R, T2, T2, S9);
    rv_lw(R, T2, 0, T2);
    rv_beqz(R, T2, slow);
}

/* (the routines) m->clk += n. t2, t3 used */
static void emit_clk_add(uint32_t n)
{
    if (!n) {
        return;
    }
    int nc = rv_new_label(R);
    rv_lw(R, T2, o_clk, S0);
    if (n < 2048) {
        rv_addi(R, T3, T2, (int32_t)n);
    } else {
        rv_li(R, T3, n);
        rv_add(R, T3, T2, T3);
    }
    rv_sw(R, T3, o_clk, S0);
    rv_bcc(R, RV_BGEU, T3, T2, nc);
    rv_lw(R, T2, o_clk + 4, S0);
    rv_addi(R, T2, T2, 1);
    rv_sw(R, T2, o_clk + 4, S0);
    rv_place(R, nc);
}

/* (the stores' routines) t1's physical address in the bus's RAM, not on a
   page translated code came from (else slow), as mips.c's store() does it:
   the D-cache written through if `cached` (a word always, a byte or
   halfword merged on a hit; its data host-order words, so the lane of byte
   k is at k ^ 3), RAM's big-endian bytes, the bus's last word (a host-order
   word too); back to ra + 8. t0-t4 used */
static void emit_bswap(int rd, int rs, int tmp, int mask);
static void emit_store_body(const mips_bus_t *bus, int size, bool cached);

/* rd = the D-cache's word for the physical address in pa: s4 + ((pa << 1)
   & s8), its tag at 0, its data at 4 (mips.h's mips_cword_t) */
static void emit_dword(int rd, int pa)
{
    rv_slli(R, rd, pa, 1);
    rv_and(R, rd, rd, S8);
    rv_add(R, rd, rd, S4);
}

/* (`fill`: a group's first store, its slot at a3 written once the store
   is known to go here: the VPN, t1 and t2 less a1) */
static void emit_store_ram(const mips_bus_t *bus, int size, int slow, bool cached, bool fill)
{
    int sh = 32 - (int)bus->ram_shift;
    emit_ram_unit(bus, slow);
    /* a page with code: code_bits[pa >> 15] bit (pa >> 12) & 7 (the byte
       first: none in its 32 KB, the common case, in four instructions) */
    int code = rv_new_label(R), no_code = rv_new_label(R);
    rv_srli(R, T3, T1, 15);
    rv_add(R, T3, T3, S10);
    rv_lbu(R, T3, 0, T3);
    rv_bnez(R, T3, code);
    rv_place(R, no_code);
    rv_slli(R, T3, T1, sh);                             /* (t2 RAM's byte: the unit's bytes + pa's offset in it) */
    rv_srli(R, T3, T3, sh);
    rv_add(R, T2, T2, T3);
    if (fill) {
        rv_srli(R, T3, A1, 12);
        rv_sw(R, T3, 0, A3);
        rv_sub(R, T3, T1, A1);
        rv_sw(R, T3, 4, A3);
        rv_sub(R, T3, T2, A1);
        rv_sw(R, T3, 8, A3);
    }
    emit_store_body(bus, size, cached);
    rv_place(R, code);                                  /* (code in the 32 KB: its page's bit) */
    rv_srli(R, T4, T1, 12);
    rv_andi(R, T4, T4, 7);
    rv_srl(R, T3, T3, T4);
    rv_andi(R, T3, T3, 1);
    rv_bnez(R, T3, slow);
    rv_jl(R, no_code);
}

/* (the stores' routines) the store at t1's physical address, t2 its byte
   in the bus's RAM: the D-cache written through if `cached`, RAM, the
   bus's last word; back to ra + 8. t0, t3, t4 used */
static void emit_store_body(const mips_bus_t *bus, int size, bool cached)
{
    int lane = size == 1 ? 3 : 2;
    if (cached) {
        emit_dword(T0, T1);                             /* (the D-cache: t0 the word) */
        if (size == 4) {
            rv_ori(R, T3, T1, 1);
            rv_sw(R, T3, 0, T0);
            rv_sw(R, A2, 4, T0);
        } else {
            int miss = rv_new_label(R);
            rv_lw(R, T3, 0, T0);
            rv_andi(R, T4, T1, -4);
            rv_ori(R, T4, T4, 1);
            rv_bcc(R, RV_BNE, T3, T4, miss);
            rv_andi(R, T3, T1, lane);
            rv_xori(R, T3, T3, lane);
            rv_add(R, T0, T0, T3);
            if (size == 1) {
                rv_sb(R, A2, 4, T0);
            } else {
                rv_sh(R, A2, 4, T0);
            }
            rv_place(R, miss);
        }
    }
    if (size == 4) {
        /* one store of the word's bytes reversed (an aligned word in an
           aligned unit): its four byte stores, into a line the P4's caches
           often miss, stalled on each other (2026-12-10: ~5% of the Tab5's
           core 1 at a play's start) */
        rv_li(R, T0, 0xFF00u);
        emit_bswap(T3, A2, T4, T0);
        rv_sw(R, T3, 0, T2);
    } else {
        for (int b = size - 1; b >= 0; b--) {
            if (b == size - 1) {
                rv_sb(R, A2, b, T2);
            } else {
                rv_srli(R, T3, A2, 8 * (size - 1 - b));
                rv_sb(R, T3, b, T2);
            }
        }
    }
    if (bus->ram_last) {
        if (size == 4) {
            rv_sw(R, A2, 0, S11);
        } else {
            rv_andi(R, T3, T1, lane);
            rv_xori(R, T3, T3, lane);
            rv_add(R, T3, T3, S11);
            if (size == 1) {
                rv_sb(R, A2, 0, T3);
            } else {
                rv_sh(R, A2, 0, T3);
            }
        }
    }
    rv_jalr(R, X0, RA, 8);
}

/* rd = the word in rs with its bytes reversed (RAM's big-endian bytes b0-b3
   read as a little-endian word: b0 << 24 | b1 << 16 | b2 << 8 | b3); mask
   holds 0xFF00, tmp is used; rd differs from rs and tmp */
static void emit_bswap(int rd, int rs, int tmp, int mask)
{
    rv_slli(R, rd, rs, 24);
    rv_srli(R, tmp, rs, 24);
    rv_or(R, rd, rd, tmp);
    rv_and(R, tmp, rs, mask);
    rv_slli(R, tmp, tmp, 8);
    rv_or(R, rd, rd, tmp);
    rv_srli(R, tmp, rs, 8);
    rv_and(R, tmp, tmp, mask);
    rv_or(R, rd, rd, tmp);
}

/* (the loads' routines) a D-cache miss at t1's physical address (cached;
   t0 its word in the cache) refilled from the bus's RAM as mips.c's refill()
   does: the block's words read into the cache (tags and host-order data),
   the bus's read wait for each added to m->clk; then on to `hit`, t0 and
   t1 kept. Outside the bus's RAM to slow. t2-t6, a2-a5 used */
static void emit_refill(const mips_t *m, int slow, int hit)
{
    const mips_bus_t *bus = &m->bus;
    int words = (int)m->dc.block, sh = 32 - (int)bus->ram_shift;
    emit_ram_unit(bus, slow);
    rv_slli(R, T3, T1, sh);                             /* (t2 the block in RAM) */
    rv_srli(R, T3, T3, sh);
    rv_andi(R, T3, T3, -4 * words);
    rv_add(R, T2, T2, T3);
    rv_andi(R, T5, T1, -4 * words);                     /* (t5 its first word's tag, t4 where it goes) */
    emit_dword(T4, T5);
    rv_ori(R, T5, T5, 1);
    rv_li(R, A5, 0xFF00);
    for (int k = 0; k < words; k++) {
        rv_lw(R, A2, 4 * k, T2);
        emit_bswap(A3, A2, A4, A5);
        rv_sw(R, A3, 8 * k + 4, T4);
        rv_sw(R, T5, 8 * k, T4);
        if (k + 1 < words) {
            rv_addi(R, T5, T5, 4);
        }
    }
    emit_clk_add((uint32_t)words * bus->ram_read_wait);
    rv_jl(R, hit);
}

/* (the loads' routines) an uncached load of RAM at t1's physical address
   (aligned), as mips.c's load() through the bus: the bytes (LB and LH
   sign-extended) into a0, the bus's read wait added to m->clk; back to ra
   + 8. Outside the bus's RAM to slow. t2, t3, a2, a4, a5 used */
static void emit_load_ram(const mips_t *m, int k, int slow)
{
    const mips_bus_t *bus = &m->bus;
    int sh = 32 - (int)bus->ram_shift;
    emit_ram_unit(bus, slow);
    rv_slli(R, T3, T1, sh);
    rv_srli(R, T3, T3, sh);
    rv_add(R, T2, T2, T3);
    switch (k) {
    case RL_LW:
        rv_lw(R, A2, 0, T2);
        rv_li(R, A5, 0xFF00);
        emit_bswap(A0, A2, A4, A5);
        break;
    case RL_LH:
    case RL_LHU:
        if (k == RL_LH) {
            rv_lb(R, A0, 0, T2);
        } else {
            rv_lbu(R, A0, 0, T2);
        }
        rv_lbu(R, A2, 1, T2);
        rv_slli(R, A0, A0, 8);
        rv_or(R, A0, A0, A2);
        break;
    case RL_LB:
        rv_lb(R, A0, 0, T2);
        break;
    default:
        rv_lbu(R, A0, 0, T2);
        break;
    }
    emit_clk_add(bus->ram_read_wait);
    rv_jalr(R, X0, RA, 8);
}

/* (the routines) a1 aligned for an access of `size` bytes, else to slow */
static void emit_align(int size, int slow)
{
    if (size > 1) {
        rv_andi(R, T0, A1, size - 1);
        rv_bnez(R, T0, slow);
    }
}

/* (the loads' routines) the D-cache at t1's physical address: its word
   (t0 there) to `miss` unless it holds the word, else the value (LB and
   LH sign-extended) into a0 and back to ra + 8; `hit` placed on that path
   (-1: none). t0, t2, t3 used */
static void emit_dc_load(int k, int miss, int hit)
{
    emit_dword(T0, T1);
    rv_lw(R, T2, 0, T0);
    if (k == RL_LW) {
        rv_ori(R, T3, T1, 1);                           /* (aligned already) */
    } else {
        rv_andi(R, T3, T1, -4);
        rv_ori(R, T3, T3, 1);
    }
    rv_bcc(R, RV_BNE, T2, T3, miss);
    if (hit >= 0) {
        rv_place(R, hit);
    }
    rv_lw(R, A0, 4, T0);
    if (k != RL_LW) {
        bool byte = k == RL_LB || k == RL_LBU;
        rv_andi(R, T3, T1, byte ? 3 : 2);
        rv_xori(R, T3, T3, byte ? 3 : 2);
        rv_slli(R, T3, T3, 3);
        rv_srl(R, A0, A0, T3);
        int sh = byte ? 24 : 16;
        rv_slli(R, A0, A0, sh);
        if (k == RL_LB || k == RL_LH) {
            rv_srai(R, A0, A0, sh);
        } else {
            rv_srli(R, A0, A0, sh);
        }
    }
    rv_jalr(R, X0, RA, 8);
}

bool jit_rv_routines(mips_t *m, mips_jit_t *j)
{
    o_hi = (int32_t)offsetof(mips_t, hi);
    o_lo = (int32_t)offsetof(mips_t, lo);
    o_pc = (int32_t)offsetof(mips_t, pc);
    o_npc = (int32_t)offsetof(mips_t, npc);
    o_ld_reg = (int32_t)offsetof(mips_t, ld_reg);
    o_ld_val = (int32_t)offsetof(mips_t, ld_val);
    o_clk = (int32_t)offsetof(mips_t, clk);
    o_hilo = (int32_t)offsetof(mips_t, hilo_ready);
    o_exc = (int32_t)offsetof(mips_t, exc_taken);
    o_chain_end = (int32_t)offsetof(mips_t, chain_end);
    o_chain_insns = (int32_t)offsetof(mips_t, chain_insns);
    if (!imm12(o_exc) || !imm12(o_hilo + 4) || !imm12(o_clk + 4) || !imm12(o_chain_insns) || sizeof(m->ld_reg) != 1 ||
        sizeof(m->exc_taken) != 1) {
        return false;
    }
    o_status = (int32_t)offsetof(mips_t, status);
    o_entryhi = (int32_t)offsetof(mips_t, entryhi);
    int32_t o_dtag = (int32_t)(offsetof(mips_t, dc) + offsetof(mips_cache_t, w));
    int32_t o_tlbc = (int32_t)offsetof(mips_t, tlbc_key);
    int32_t o_tlbc_lo = (int32_t)(offsetof(mips_t, tlbc_lo) - offsetof(mips_t, tlbc_key));
    o_memo = (int32_t)offsetof(mips_t, jit_memo) - (int32_t)offsetof(mips_t, tlbc_key);
    if (!imm12(o_status) || !imm12(o_entryhi) || !imm12(o_dtag) || !imm12(o_tlbc_lo)) {
        return false;
    }
    /* the bus's RAM inline (stores, the loads' refills, uncached loads):
       with its table (units of a page at least, all below the pages
       translated code can come from) and a D-cache */
    const mips_bus_t *bus = &m->bus;
    bool ram = bus->ram && m->dc.w && bus->ram_shift >= 12 && bus->ram_shift < 32 && bus->ram_units &&
               ((uint64_t)bus->ram_units << bus->ram_shift) <= JIT_PHYS_PAGES * 4096ull;
    /* the indirect jumps' table first (16-byte entries, aligned: one lui
       reaches all three words) */
    j->jr = (jit_jr_t *)(((uintptr_t)j->top + 15) & ~(uintptr_t)15);
    j->top = (uint8_t *)(j->jr + JIT_JR);
    if (j->top > j->end) {
        return false;
    }
    R->start = R->p = (uint32_t *)j->top;
    R->end = (uint32_t *)j->end;
    R->full = false;
    R->nlabels = R->nfixups = 0;
    /* the prologue (a0 m, a1 the block): ra, s0-s11 kept; what doesn't
       change inside a chain (CP0's moves aren't translated, an exception
       leaves it) for the loads' and stores' routines: s3 the TLB's recent
       lookups, s4 the D-cache's words (tag and data side by side), s5
       unused, s6 the ASID, s7 KUc, s8 the mask of a word's offset there
       (pa << 1), s9 the bus's RAM units, s10 the translator's pages with
       code (code_bits), s11 the bus's last word */
    j->enter = addr32(R->p);
    rv_addi(R, SP, SP, -64);
    rv_sw(R, RA, 60, SP);
    for (int k = 0; k < 12; k++) {
        rv_sw(R, k < 2 ? S0 + k : S2 + k - 2, 56 - 4 * k, SP);
    }
    rv_mv(R, S0, A0);
    rv_mv(R, S2, X0);                                   /* (the instructions of a chain's linked blocks) */
    rv_li(R, T0, (uint32_t)o_tlbc);
    rv_add(R, S3, S0, T0);
    rv_lw(R, S4, o_dtag, S0);
    rv_lw(R, T0, o_entryhi, S0);
    rv_slli(R, T0, T0, 20);
    rv_srli(R, T0, T0, 26);
    rv_slli(R, S6, T0, 6);
    rv_lw(R, T0, o_status, S0);
    rv_andi(R, S7, T0, (int32_t)MIPS_SR_KUC);
    rv_li(R, S8, m->dc.mask * 8);
    if (ram) {
        rv_li(R, S9, addr32(bus->ram));
        rv_li(R, S10, addr32(j->code_bits));
        rv_li(R, S11, addr32(bus->ram_last));
    }
    rv_jalr(R, X0, A1, 0);
    /* the exit (a0 the record): back to the dispatcher */
    j->exit = addr32(R->p);
    rv_sw(R, S2, o_chain_insns, S0);
    rv_lw(R, RA, 60, SP);
    for (int k = 0; k < 12; k++) {
        rv_lw(R, k < 2 ? S0 + k : S2 + k - 2, 56 - 4 * k, SP);
    }
    rv_addi(R, SP, SP, 64);
    rv_ret(R);
    /* an exception's record from a routine (its block's instructions added
       to s2 there) */
    uint32_t exc_rec = addr32(R->p);
    rv_word(R, JIT_PC_SET);
    rv_word(R, JIT_WHY(JIT_W_EXC));
    /* a block's end (t1 its clocks pending; back to ra): m->clk += t1, t2 the
       clock less m->chain_end (>= 0: the chain's time is up). t0, t3 used */
    s_rtail = addr32(R->p);
    {
        int nc = rv_new_label(R);
        rv_lw(R, T0, o_clk, S0);
        rv_add(R, T3, T0, T1);
        rv_sw(R, T3, o_clk, S0);
        rv_bcc(R, RV_BGEU, T3, T0, nc);
        rv_lw(R, T0, o_clk + 4, S0);
        rv_addi(R, T0, T0, 1);
        rv_sw(R, T0, o_clk + 4, S0);
        rv_place(R, nc);
        rv_lw(R, T2, o_chain_end, S0);
        rv_sub(R, T2, T3, T2);
        rv_jalr(R, X0, RA, 0);
    }
    /* a JR's or JALR's end (jr_exit(): s1 the target, t1 the clocks
       pending, ra at the record, JIT_PC_SET and the instructions |
       JIT_JRT): m->clk += t1; while the chain may go on, the target's
       physical page (kseg0 and kseg1 in kernel mode by arithmetic, kuseg
       from the TLB's recent lookups, valid; kseg2 or a miss: out), then
       its entry in j->jr: the same VA and page, on to its block with the
       instructions counted in s2. Else out to the dispatcher, m->pc the
       target. t0-t3 used */
    s_rjr = addr32(R->p);
    {
        int nc = rv_new_label(R), miss = rv_new_label(R), kseg = rv_new_label(R), look = rv_new_label(R);
        rv_lw(R, T0, o_clk, S0);
        rv_add(R, T3, T0, T1);
        rv_sw(R, T3, o_clk, S0);
        rv_bcc(R, RV_BGEU, T3, T0, nc);
        rv_lw(R, T0, o_clk + 4, S0);
        rv_addi(R, T0, T0, 1);
        rv_sw(R, T0, o_clk + 4, S0);
        rv_place(R, nc);
        rv_lw(R, T2, o_chain_end, S0);
        rv_sub(R, T2, T3, T2);
        rv_bcc(R, RV_BGE, T2, X0, miss);                /* (the chain's time is up) */
        rv_bcc(R, RV_BLT, S1, X0, kseg);
        rv_srli(R, T0, S1, 12);                         /* (kuseg: the recent lookups, as emit_translate()) */
        rv_srli(R, T1, S1, 22);
        rv_xor(R, T0, T0, T1);
        rv_andi(R, T0, T0, MIPS_TLB_CACHE - 1);
        rv_slli(R, T0, T0, 2);
        rv_add(R, T0, T0, S3);
        rv_lw(R, T1, 0, T0);
        rv_srli(R, T2, S1, 12);
        rv_slli(R, T2, T2, 12);
        rv_or(R, T2, T2, S6);
        rv_bcc(R, RV_BNE, T1, T2, miss);
        rv_lw(R, T1, o_tlbc_lo, T0);
        rv_andi(R, T2, T1, (int32_t)MIPS_LO_V);
        rv_beqz(R, T2, miss);
        rv_srli(R, T1, T1, 12);
        rv_slli(R, T1, T1, 12);
        rv_jl(R, look);
        rv_place(R, kseg);                              /* (kseg0, kseg1: in kernel mode only) */
        rv_bnez(R, S7, miss);
        rv_srli(R, T0, S1, 30);
        rv_addi(R, T0, T0, -2);
        rv_bnez(R, T0, miss);
        rv_slli(R, T1, S1, 3);
        rv_srli(R, T1, T1, 15);
        rv_slli(R, T1, T1, 12);
        rv_place(R, look);                              /* (t1 the target's physical page) */
        uint32_t tab = addr32(j->jr);
        int32_t lo = (int32_t)(tab << 20) >> 20;        /* (-2048..2032: the entry's words reach lo + 8) */
        rv_slli(R, T0, S1, 30 - JIT_JR_BITS);
        rv_srli(R, T0, T0, 28 - JIT_JR_BITS);           /* ((va >> 2) & (JIT_JR - 1)) * 16 */
        rv_lui(R, T2, (tab - (uint32_t)lo) >> 12);
        rv_add(R, T0, T0, T2);
        rv_lw(R, T2, lo, T0);
        rv_bcc(R, RV_BNE, T2, S1, miss);
        rv_lw(R, T2, lo + 4, T0);
        rv_bcc(R, RV_BNE, T2, T1, miss);
        rv_lw(R, T2, lo + 8, T0);
        rv_lw(R, T0, 4, RA);
        rv_andi(R, T0, T0, 0x7FF);                      /* (the instructions: JIT_MAX_INSNS at most) */
        rv_add(R, S2, S2, T0);
        rv_jalr(R, X0, T2, 0);
        rv_place(R, miss);
        rv_sw(R, S1, o_pc, S0);
        rv_mv(R, A0, RA);
        jal_abs(X0, j->exit);
    }
    /* the loads (a1 the address, ra at the site's record: the PC | delay
       slot, the clocks pending | the instructions before << 16; back to ra +
       8 with the value in a0): a D-cache hit through emit_translate(), a
       miss in the bus's RAM refilled there (blocks of up to 8 words), an
       uncached load of RAM (kseg1, the TLB's uncached pages); else the
       helper */
    static const void *const lhelper[RL_N] = {
        (const void *)mips_jit_lb, (const void *)mips_jit_lbu, (const void *)mips_jit_lh,
        (const void *)mips_jit_lhu, (const void *)mips_jit_lw,
    };
    bool refills = ram && m->dc.block <= 8;
    s_memo = ram && refills && imm12(o_memo) && imm12(o_memo + 16 * MIPS_JIT_MEMO);
    for (int k = 0; k < RL_N; k++) {
        s_rload[k] = addr32(R->p);
        int slow = rv_new_label(R), miss = rv_new_label(R), hit = rv_new_label(R), uncached = rv_new_label(R);
        int dc = rv_new_label(R);
        emit_align(k == RL_LW ? 4 : (k == RL_LH || k == RL_LHU) ? 2 : 1, slow);
        emit_translate(slow, false, o_tlbc_lo, ram ? uncached : -1);
        if (!m->dc.w) {                                 /* (t1 the physical address) */
            rv_jl(R, slow);
        } else {
            rv_place(R, dc);
            emit_dc_load(k, refills ? miss : slow, hit);
            if (refills) {
                rv_place(R, miss);
                emit_refill(m, slow, hit);
            }
            if (ram) {
                rv_place(R, uncached);                  /* (kseg1, the TLB's uncached pages: RAM alone) */
                emit_load_ram(m, k, slow);
            }
        }
        if (s_memo) {
            /* a group's first: as above, its slot written once the page is
               known cached (uncached: emptied) */
            int first = rv_new_label(R), unc = rv_new_label(R);
            s_rload_m[0][k] = addr32(R->p);
            emit_align(k == RL_LW ? 4 : (k == RL_LH || k == RL_LHU) ? 2 : 1, slow);
            rv_place(R, first);
            emit_translate(slow, false, o_tlbc_lo, unc);
            rv_srli(R, T3, A1, 12);
            rv_sw(R, T3, 0, A3);
            rv_sub(R, T3, T1, A1);
            rv_sw(R, T3, 4, A3);
            rv_jl(R, dc);
            rv_place(R, unc);
            rv_li(R, T3, JIT_MEMO_NONE);
            rv_sw(R, T3, 0, A3);
            rv_jl(R, uncached);
            /* a later one: the slot's page while the VPN is the same */
            s_rload_m[1][k] = addr32(R->p);
            emit_align(k == RL_LW ? 4 : (k == RL_LH || k == RL_LHU) ? 2 : 1, slow);
            rv_lw(R, T1, 0, A3);
            rv_srli(R, T2, A1, 12);
            rv_bcc(R, RV_BNE, T1, T2, first);
            rv_lw(R, T1, 4, A3);
            rv_add(R, T1, A1, T1);
            emit_dc_load(k, miss, -1);
        }
        rv_place(R, slow);
        emit_slow(lhelper[k], false, exc_rec, j->exit);
    }
    /* the stores (a1 the address, a2 the value, ra at the site's record as
       a load's; back to ra + 8): RAM through emit_translate() and
       emit_store_ram(), cached or not (kseg1: the PROM clears memory so,
       16 MB after its chime), not on a page translated code came from (the
       helper drops its blocks); else the helper */
    static const void *const shelper[RS_N] = {
        (const void *)mips_jit_sb, (const void *)mips_jit_sh, (const void *)mips_jit_sw,
    };
    s_rstore[0] = 0;
    for (int k = 0; ram && k < RS_N; k++) {
        int size = k == RS_SB ? 1 : k == RS_SH ? 2 : 4;
        s_rstore[k] = addr32(R->p);
        int slow = rv_new_label(R), uncached = rv_new_label(R);
        emit_align(size, slow);
        emit_translate(slow, true, o_tlbc_lo, uncached);
        emit_store_ram(bus, size, slow, true, false);
        rv_place(R, uncached);                          /* (kseg1, the TLB's uncached pages: RAM alone) */
        emit_store_ram(bus, size, slow, false, false);
        if (s_memo) {
            /* a group's first: as above, its slot written once the store is
               known to go into the bus's RAM through the D-cache on a page
               without code (uncached: emptied) */
            int first = rv_new_label(R), unc = rv_new_label(R);
            s_rstore_m[0][k] = addr32(R->p);
            emit_align(size, slow);
            rv_place(R, first);
            emit_translate(slow, true, o_tlbc_lo, unc);
            emit_store_ram(bus, size, slow, true, true);
            rv_place(R, unc);
            rv_li(R, T3, JIT_MEMO_NONE);
            rv_sw(R, T3, 0, A3);
            rv_jl(R, uncached);
            /* a later one: the slot's page and RAM while the VPN is the same */
            s_rstore_m[1][k] = addr32(R->p);
            emit_align(size, slow);
            rv_lw(R, T1, 0, A3);
            rv_srli(R, T2, A1, 12);
            rv_bcc(R, RV_BNE, T1, T2, first);
            rv_lw(R, T1, 4, A3);
            rv_add(R, T1, A1, T1);
            rv_lw(R, T2, 8, A3);
            rv_add(R, T2, A1, T2);
            emit_store_body(bus, size, true);
        }
        rv_place(R, slow);
        emit_slow(shelper[k], true, exc_rec, j->exit);
    }
    /* a stub's mapping check (jit_rv_stub(); t3 at its record: the target's
       VA in kuseg, its physical page): while va maps to that page (the TLB's
       recent lookups, valid), on past the record; else out to the
       dispatcher at va (the linked exit's instructions already in s2, a
       load still in flight). t0-t2 used */
    uint32_t xmiss_rec = addr32(R->p);
    rv_word(R, JIT_PC_SET);
    rv_word(R, JIT_WHY(JIT_W_XMISS));
    s_rxchk = addr32(R->p);
    {
        int miss = rv_new_label(R);
        rv_lw(R, T0, 0, T3);
        rv_srli(R, T1, T0, 12);                         /* (as s_rjr) */
        rv_srli(R, T2, T0, 22);
        rv_xor(R, T1, T1, T2);
        rv_andi(R, T1, T1, MIPS_TLB_CACHE - 1);
        rv_slli(R, T1, T1, 2);
        rv_add(R, T1, T1, S3);
        rv_lw(R, T2, 0, T1);
        rv_srli(R, T0, T0, 12);
        rv_slli(R, T0, T0, 12);
        rv_or(R, T0, T0, S6);
        rv_bcc(R, RV_BNE, T2, T0, miss);
        rv_lw(R, T2, o_tlbc_lo, T1);
        rv_andi(R, T0, T2, (int32_t)MIPS_LO_V);
        rv_beqz(R, T0, miss);
        rv_srli(R, T2, T2, 12);
        rv_slli(R, T2, T2, 12);
        rv_lw(R, T0, 4, T3);
        rv_bcc(R, RV_BNE, T2, T0, miss);
        rv_jalr(R, X0, T3, 8);
        rv_place(R, miss);
        rv_lw(R, T0, 0, T3);
        rv_sw(R, T0, o_pc, S0);
        rv_li(R, A0, xmiss_rec);
        jal_abs(X0, j->exit);
    }
    /* a stub's load in flight (t3 at its record: the target's entry, its
       first word when linked): while that word is there (a dropped block's
       entry jumps back to its pre-header) m->ld_val into the register
       m->ld_reg names (never 0: a load into r0 isn't left in flight), which
       is then none; on to the entry either way.
       t0-t2 used */
    s_rflight = addr32(R->p);
    {
        int go = rv_new_label(R);
        rv_lw(R, T0, 0, T3);
        rv_lw(R, T1, 0, T0);
        rv_lw(R, T2, 4, T3);
        rv_bcc(R, RV_BNE, T1, T2, go);
        rv_lbu(R, T1, o_ld_reg, S0);
        rv_lw(R, T2, o_ld_val, S0);
        rv_slli(R, T1, T1, 2);
        rv_add(R, T1, T1, S0);
        rv_sw(R, T2, 0, T1);
        rv_sb(R, X0, o_ld_reg, S0);
        rv_place(R, go);
        rv_jalr(R, X0, T0, 0);
    }
    if (R->full || !rv_link(R)) {
        return false;
    }
    j->top = (uint8_t *)R->p;
    return true;
}
#endif
