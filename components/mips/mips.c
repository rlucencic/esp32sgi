/*
 * The MIPS I integer unit and the R3000A's CP0 (mips.h), from the IDT R30xx
 * Family Software Reference Manual ([R30xx]: the ISA in its Appendix A, CP0
 * in chapters 3-7, the timing in chapter 13) and the IDT79R3051 Family
 * Hardware User's Manual ([R3051]: CP0, the TLB and the exceptions in
 * chapters 4-5); the manuals' errata as docs/hardware.md records them.
 *
 * pc is the instruction to run, npc the one after it: a branch or jump sets
 * the new npc, so its delay slot (at pc + 4) runs first, taken or not; MIPS I
 * has no annulling branches. delay says pc is such a slot (EPC then points
 * at the branch and Cause.BD is set). The load delay as the R3000's
 * pipeline has it: a load's value reaches its register after the next
 * instruction read its operands (ld_reg/ld_val, written at that
 * instruction's end); if that instruction writes the register itself, its
 * value wins (it writes back a stage later); LWL/LWR merge with the value
 * in flight ([R30xx] ch. 13); an exception lets the load in flight finish.
 *
 * Exceptions are precise: an instruction that takes one changes nothing but
 * what the exception does. Interrupts are taken between instructions, the
 * interrupted one's address in EPC, after its fetch (a fetch's exception
 * comes first).
 */
#include <string.h>
#include "mips_internal.h"
#ifdef MIPS_JIT
#include "mips_jit.h"
#endif

#define OP(i)       ((i) >> 26)
#define RS(i)       (((i) >> 21) & 31)
#define RT(i)       (((i) >> 16) & 31)
#define RD(i)       (((i) >> 11) & 31)
#define SA(i)       (((i) >> 6) & 31)
#define FN(i)       ((i) & 63)
#define SIMM(i)     ((uint32_t)(int32_t)(int16_t)(i))
#define UIMM(i)     ((i) & 0xFFFFu)

/* Latencies ([R30xx] table 13.1: the late-result counts): MFHI/MFLO stall
 * until MULT's 11 or DIV's 35 later instructions would have passed
 */
enum { LAT_MULT = 11, LAT_DIV = 35 };

enum { ACC_FETCH, ACC_LOAD, ACC_STORE };

/* CP0's writable bits */
#define SR_WRITABLE     0xF247FF3Fu     /* CU3-0, RE, BEV, PZ, SwC, IsC, IM, the KU/IE stack (+CM below) */
#define LO_MASK         0xFFFFFF00u
#define HI_MASK         0xFFFFFFC0u
#define HI_ASID         0x00000FC0u

/* ---- Registers ---- */

static inline void W(mips_t *m, int r, uint32_t v)
{
    if (r) {
        m->r[r] = v;
#ifdef MIPS_III
        m->r64[r] = (uint64_t)(int64_t)(int32_t)v;
#endif
        if (r == m->ld_reg) {
            m->ld_reg = 0;              /* (the later write wins over the load in flight) */
        }
    }
}

#ifdef MIPS_III
static inline uint64_t R64(const mips_t *m, int r)
{
    return m->r64[r];
}

static inline void W64(mips_t *m, int r, uint64_t v)
{
    if (r) {
        m->r64[r] = v;
        m->r[r] = (uint32_t)v;
        if (r == m->ld_reg) {
            m->ld_reg = 0;
        }
    }
}

void mips_set_reg64(mips_t *m, int r, uint64_t v)
{
    if (r & 31) {
        m->r64[r & 31] = v;
        m->r[r & 31] = (uint32_t)v;
    }
}
#endif

/* A load's (MFC0's, MFC1's, CFC1's) result: written after the next instruction
 * (on MIPS III, loads are interlocked with no delay slot: written immediately)
 */
static inline void delayed(mips_t *m, int r, uint32_t v)
{
#ifdef MIPS_III
    if (m->model.mips3) {
        W(m, r, v);
        return;
    }
#endif
    m->nld_reg = (uint8_t)r;
    m->nld_val = v;
}

void mips_set_reg(mips_t *m, int r, uint32_t v)
{
    if (r & 31) {
        m->r[r & 31] = v;
#ifdef MIPS_III
        m->r64[r & 31] = (uint64_t)(int64_t)(int32_t)v;
#endif
    }
}

uint32_t mips_random(const mips_t *m)
{
    const uint32_t span = MIPS_TLB_ENTRIES - MIPS_TLB_WIRED;
    uint64_t d = m->clk - m->random_epoch;              /* d % span by 32-bit steps (a 64-bit one is a
                                                           libgcc call on the board, every TLBWR's) */
    uint32_t r = ((uint32_t)(d >> 32) % span * (uint32_t)((1ull << 32) % span) + (uint32_t)d % span) % span;
    return (MIPS_TLB_ENTRIES - 1) - r;
}

static inline bool is_user(const mips_t *m)
{
#ifdef MIPS_III
    if (m->model.mips3) {
        return ((m->status & 0x18u) == 0x10u) && !(m->status & 0x06u);
    }
#endif
    return (m->status & MIPS_SR_KUC) != 0;
}

#ifdef MIPS_III
static void umul64_128(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
    uint64_t a0 = (uint32_t)a, a1 = a >> 32;
    uint64_t b0 = (uint32_t)b, b1 = b >> 32;
    uint64_t p00 = a0 * b0;
    uint64_t p01 = a0 * b1;
    uint64_t p10 = a1 * b0;
    uint64_t p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (uint32_t)p01 + (uint32_t)p10;
    *lo = (p00 & 0xFFFFFFFFu) | (mid << 32);
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

static void smul64_128(int64_t a, int64_t b, uint64_t *hi, uint64_t *lo)
{
    umul64_128((uint64_t)a, (uint64_t)b, hi, lo);
    if (a < 0) *hi -= (uint64_t)b;
    if (b < 0) *hi -= (uint64_t)a;
}
#endif

static void update_caches(mips_t *m)
{
    bool swapped = !m->model.mips3 && (m->status & MIPS_SR_SWC) != 0;
    m->icur = swapped ? &m->dc : &m->ic;
    m->dcur = swapped ? &m->ic : &m->dc;
}

/* ---- Init, reset ---- */

static uint32_t cache_words(int kb)
{
    return kb > 0 ? (uint32_t)kb * 256u : 0;
}

static uint32_t block_words(int words)
{
    return (words == 4 || words == 8 || words == 16 || words == 32) ? (uint32_t)words : 1;
}

uint32_t mips_cache_bytes(const mips_model_t *model)
{
    return (cache_words(model->icache_kb) + cache_words(model->dcache_kb)) * 8;
}

uint32_t mips_icache_bytes(const mips_model_t *model)
{
    return cache_words(model->icache_kb) * 8;
}

uint32_t mips_dcache_bytes(const mips_model_t *model)
{
    return cache_words(model->dcache_kb) * 8;
}

static void setup_cache(mips_cache_t *c, uint32_t words, uint32_t block, uint32_t **mem)
{
    if (!words) {
        memset(c, 0, sizeof(*c));
        return;
    }
    if (block > words) {
        block = words;
    }
    c->w = (mips_cword_t *)*mem;
    *mem += 2 * words;
    c->mask = words - 1;
    c->block = block;
    memset(c->w, 0, words * sizeof(mips_cword_t));
}

void mips_init(mips_t *m, const mips_model_t *model, const mips_bus_t *bus, void *cache_mem)
{
    mips_init_split(m, model, bus, cache_mem, cache_mem ? (uint8_t *)cache_mem + mips_icache_bytes(model) : NULL);
}

void mips_init_split(mips_t *m, const mips_model_t *model, const mips_bus_t *bus, void *icache_mem,
                     void *dcache_mem)
{
    memset(m, 0, sizeof(*m));
    m->model = *model;
    if (!m->model.fpu) {
        m->model.fcr0 = 0;
    }
    m->bus = *bus;
    uint32_t *imem = icache_mem, *dmem = dcache_mem;
    setup_cache(&m->ic, cache_words(model->icache_kb), block_words(model->iblock), &imem);
    setup_cache(&m->dc, cache_words(model->dcache_kb), block_words(model->dblock), &dmem);
    /* The TLB's power-on state is random ([R30xx] ch. 7); entries that
       match nothing (VPNs in kseg0, never translated) stand for one without
       duplicates */
    for (int i = 0; i < MIPS_TLB_ENTRIES; i++) {
        m->tlb[i].hi = (0x80000u + (uint32_t)i) << 12;
        m->tlb[i].lo = 0;
    }
#ifdef MIPS_III
    for (int i = 0; i < 48; i++) {
        m->tlb3[i].hi = (0x80000u + (uint32_t)i * 2u) << 12;
        m->tlb3[i].lo0 = m->tlb3[i].lo1 = m->tlb3[i].mask = 0;
    }
#endif
    mips_tlb_changed(m);
    m->ts_e[0] = m->ts_e[1] = -1;
    m->status = MIPS_SR_BEV;
    update_caches(m);
    mips_reset(m);
}

void mips_reset(mips_t *m)
{
    /* [R3051] §5 "Reset Exception"; [R30xx] ch. 7: EPC the instruction
       reset interrupted, most registers kept */
    m->epc = m->pc;
    m->status &= ~(MIPS_SR_SWC | MIPS_SR_KUC | MIPS_SR_IEC | MIPS_SR_TS);
    m->status |= MIPS_SR_BEV;
#ifdef MIPS_III
    if (m->model.mips3) {
        m->errorepc = m->pc;
        m->status |= 4u;                /* ERL */
        m->config = (m->model.config & ~0x3Fu) | 0x8000u;            /* big-endian bus (Config.BE) */
    }
#endif
    m->random_epoch = m->clk;
    m->pc = 0xBFC00000u;
    m->npc = m->pc + 4;
    m->delay = false;
    m->ld_reg = m->nld_reg = 0;
    update_caches(m);
}

void mips_set_irq(mips_t *m, uint8_t lines)
{
    m->irq = lines & 0x3F;
    if ((!m->model.mips3 || !(m->status & 6u)) && (m->status & MIPS_SR_IEC) && (((m->cause & 0x300u) | mips_ip_lines(m)) & m->status & MIPS_SR_IM)) {
        m->chain_end = (uint32_t)m->clk;                /* (translated code: back to the dispatcher, which takes it) */
    }
}

void mips_set_cpcond(mips_t *m, int n, bool level)
{
    uint8_t bit = (uint8_t)(1u << (n & 3));
    m->cpcond = level ? (m->cpcond | bit) : (m->cpcond & ~bit);
}

/* ---- Exceptions ---- */

void mips_exception(mips_t *m, int code, bool utlb)
{
    /* the load in flight had reached its register ([R30xx] §6's refill
       handler relies on it) */
    if (m->ld_reg) {
        m->r[m->ld_reg] = m->ld_val;
    }
    m->ld_reg = m->nld_reg = 0;
#ifdef MIPS_III
    if (m->model.mips3) {
        /* R4000 keeps EPC and BD on a nested exception. */
        bool nested = (m->status & 2u) != 0;
        if (!nested) {
            m->epc = m->delay ? m->pc - 4 : m->pc;
            m->cause = (m->cause & ~MIPS_CAUSE_BD) | (m->delay ? MIPS_CAUSE_BD : 0);
        }
        m->cause = (m->cause & ~(MIPS_CAUSE_CE | 0x7Cu)) | (uint32_t)code << 2;
        m->status |= 2u;
        m->pc = (m->status & MIPS_SR_BEV ? 0xBFC00200u : 0x80000000u)
                + (utlb && !nested ? 0 : 0x180u);
        goto vector;
    }
#endif
    uint32_t bd = 0;
    m->epc = m->pc;
    if (m->delay) {
        m->epc = m->pc - 4;
        bd = MIPS_CAUSE_BD;
    }
    m->cause = (m->cause & ~(MIPS_CAUSE_BD | MIPS_CAUSE_CE | 0x7Cu)) | bd | (uint32_t)code << 2;
    /* push the KU/IE stack: kernel mode, interrupts off */
    m->status = (m->status & ~0x3Fu) | ((m->status << 2) & 0x3Cu);
    uint32_t base = (m->status & MIPS_SR_BEV) ? 0xBFC00100u : 0x80000000u;
    m->pc = base + (utlb ? 0 : 0x80);
#ifdef MIPS_III
vector:
#endif
    m->npc = m->pc + 4;
    m->delay = false;
    m->exceptions++;
    m->last_exc = (uint8_t)code;
    m->exc_taken = true;
}

static void address_error(mips_t *m, uint32_t va, bool store)
{
    /* BadVAddr only: Context's and EntryHi's VPN undefined ([R3051] §5): kept */
    m->badvaddr = va;
    mips_exception(m, store ? MIPS_EXC_ADES : MIPS_EXC_ADEL, false);
}

static void tlb_exception(mips_t *m, uint32_t va, int code, bool utlb)
{
    m->badvaddr = va;
    m->context = (m->context & 0xFFE00000u) | ((va >> 10) & 0x001FFFFCu);
    m->entryhi = (va & 0xFFFFF000u) | (m->entryhi & HI_ASID);
    mips_exception(m, code, utlb);
}

static void unusable(mips_t *m, int cop)
{
    mips_exception(m, MIPS_EXC_CPU, false);
    m->cause |= (uint32_t)cop << 28;
}

/* ---- The TLB ---- */

static inline bool tlb_match(const mips_t *m, int e, uint32_t vpn, uint32_t asid)
{
    uint32_t hi = m->tlb[e].hi;
    return (hi & 0xFFFFF000u) == vpn && ((m->tlb[e].lo & MIPS_LO_G) || (hi & HI_ASID) == asid);
}

/* The entries by VPN (mips.h's tlb_vpn): a VPN's two words of entries.
   Only entries with the VPN can match it, so a search over its bucket's
   entries in order finds what the scan of all 64 found */
_Static_assert(MIPS_TLB_ENTRIES == 64, "tlb_vpn: two words a bucket");

static inline uint32_t *tlb_bucket(mips_t *m, uint32_t vpn)
{
    return &m->tlb_vpn[2 * (((vpn >> 12) ^ (vpn >> 18)) & (MIPS_TLB_BUCKETS - 1))];
}

/* Entry e into its VPN's bucket, or out of it */
static inline void tlb_vpn_mark(mips_t *m, int e, bool in)
{
    uint32_t *w = &tlb_bucket(m, m->tlb[e].hi & 0xFFFFF000u)[e >> 5], bit = 1u << (e & 31);
    *w = in ? *w | bit : *w & ~bit;
}

/* x's lowest set bit (x not 0): the P4 has no ctz, and libgcc's
   __ctzsi2 would run from flash */
static const uint8_t s_debruijn[32] = {
    0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8,
    31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9
};

static inline int lowest_bit(uint32_t x)
{
    return s_debruijn[((x & -x) * 0x077CB531u) >> 27];
}

/* Every entry compared: two matches shut the TLB down ([R30xx] ch. 6: a
 * translation or a probe of such an address); the entry, or -1. Two
 * entries alike in every bit count as one (ours, 2026-12-05): IRIX 5.3
 * makes such pairs in its normal running (its double-fault path drops a
 * process's page-table page into a random entry while the kernel stack
 * holds wired entry 1, and the return to user mode writes the same page
 * into entry 1 again), thousands a minute under X, and runs on real
 * Indigos; the manuals' contention ("damage to the chip") can only come
 * from entries that differ
 */
static int tlb_search(mips_t *m, uint32_t vpn, uint32_t asid)
{
    int found = -1;
    const uint32_t *bucket = tlb_bucket(m, vpn);
    for (int h = 0; h < 2; h++) {
        for (uint32_t b = bucket[h]; b; b &= b - 1) {
            int e = 32 * h + lowest_bit(b);
            if (!tlb_match(m, e, vpn, asid)) {
                continue;
            }
            if (found >= 0 && m->tlb[e].hi == m->tlb[found].hi && m->tlb[e].lo == m->tlb[found].lo) {
                continue;                               /* (the same mapping twice) */
            }
            if (found >= 0) {
                if (!(m->status & MIPS_SR_TS)) {
                    m->ts_e[0] = (int8_t)found;
                    m->ts_e[1] = (int8_t)e;
                    m->ts_va = vpn | asid;
                    m->ts_pc = m->pc;
                    for (int i = 0; i < 2; i++) {
                        m->ts_hi[i] = m->tlb[m->ts_e[i]].hi;
                        m->ts_lo[i] = m->tlb[m->ts_e[i]].lo;
                    }
                }
                m->status |= MIPS_SR_TS;
                mips_tlb_changed(m);                    /* (a shut-down TLB maps nothing) */
                return -1;
            }
            found = e;
        }
    }
    return found;
}

/* ---- The TLB's recent lookups (mips.h) ---- */

static inline uint32_t tlbc_slot(uint32_t vpn)
{
    return ((vpn >> 12) ^ (vpn >> 22)) & (MIPS_TLB_CACHE - 1);
}

void mips_tlb_changed(mips_t *m)
{
    for (int i = 0; i < MIPS_TLB_CACHE; i++) {
        m->tlbc_key[i] = 1;
    }
    memset(m->tlb_vpn, 0, sizeof(m->tlb_vpn));         /* (the index made again: tlb[] written directly) */
    for (int e = 0; e < MIPS_TLB_ENTRIES; e++) {
        tlb_vpn_mark(m, e, true);
    }
}

/* The EntryLo vpn and asid matched last (still the TLB's: a write empties
   the slots of the entry's old and new VPN, a shutdown all of them) */
static inline bool tlbc_get(const mips_t *m, uint32_t vpn, uint32_t asid, uint32_t *lo)
{
    uint32_t s = tlbc_slot(vpn);
    if (m->tlbc_key[s] == (vpn | asid)) {
        *lo = m->tlbc_lo[s];
        return true;
    }
    return false;
}

static inline void tlbc_put(mips_t *m, uint32_t vpn, uint32_t asid, uint32_t lo)
{
    uint32_t s = tlbc_slot(vpn);
    m->tlbc_key[s] = vpn | asid;
    m->tlbc_lo[s] = lo;
}

/* kuseg and kseg2. A shut-down TLB maps nothing (its translations are
 * undefined [R3051] ch. 4; our choice: misses)
 */
static bool tlb_translate(mips_t *m, uint32_t va, int acc, uint32_t *pa, bool *cached)
{
    uint32_t vpn = va & 0xFFFFF000u, asid = m->entryhi & HI_ASID, lo = 0;
    bool found = false;
    if (!(m->status & MIPS_SR_TS)) {
        found = tlbc_get(m, vpn, asid, &lo);
        if (!found) {
            int e = tlb_search(m, vpn, asid);
            if (e >= 0) {
                lo = m->tlb[e].lo;
                tlbc_put(m, vpn, asid, lo);
                found = true;
            }
        }
    }
    int code = acc == ACC_STORE ? MIPS_EXC_TLBS : MIPS_EXC_TLBL;
    if (!found) {
        /* no match: kuseg's refill through the UTLB vector, kseg2's the general */
        tlb_exception(m, va, code, (int32_t)va >= 0);
        return false;
    }
    if (!(lo & MIPS_LO_V)) {
        tlb_exception(m, va, code, false);
        return false;
    }
    if (acc == ACC_STORE && !(lo & MIPS_LO_D)) {
        tlb_exception(m, va, MIPS_EXC_MOD, false);
        return false;
    }
    *pa = (lo & 0xFFFFF000u) | (va & 0xFFFu);
    *cached = !(lo & MIPS_LO_N);
    return true;
}

/* The segments: kuseg (mapped; the only one in user mode), kseg0 (unmapped,
 * cached), kseg1 (unmapped, uncached), kseg2 (mapped)
 */
#ifdef MIPS_III
static int tlb3_search(const mips_t *m, uint32_t va, uint32_t asid)
{
    for (int i = 0; i < 48; i++) {
        uint32_t mask = m->tlb3[i].mask;
        uint32_t vpn_mask = ~(mask | 0x1FFFu);
        if ((m->tlb3[i].hi & vpn_mask) != (va & vpn_mask)) {
            continue;
        }
        bool global = ((m->tlb3[i].lo0 & m->tlb3[i].lo1) & 1u) != 0;
        if (global || (m->tlb3[i].hi & 0xFFu) == asid) {
            return i;
        }
    }
    return -1;
}

static bool tlb3_translate(mips_t *m, uint32_t va, int acc, uint32_t *pa, bool *cached)
{
    int e = tlb3_search(m, va, m->entryhi & 0xFFu);
    int code = acc == ACC_STORE ? MIPS_EXC_TLBS : MIPS_EXC_TLBL;
    if (e < 0) {
        tlb_exception(m, va, code, (int32_t)va >= 0);
        return false;
    }
    uint32_t half_mask = (m->tlb3[e].mask >> 1) | 0xFFFu;
    uint32_t odd_bit = half_mask + 1u;
    uint32_t lo = (va & odd_bit) ? m->tlb3[e].lo1 : m->tlb3[e].lo0;
    if (!(lo & 2u)) {                   /* V bit */
        tlb_exception(m, va, code, false);
        return false;
    }
    if (acc == ACC_STORE && !(lo & 4u)) { /* D bit */
        tlb_exception(m, va, MIPS_EXC_MOD, false);
        return false;
    }
    uint32_t pfn = (lo >> 6) & 0xFFFFFu;
    *pa = ((pfn << 12) & ~half_mask) | (va & half_mask);
    *cached = (((lo >> 3) & 7u) != 2u);
    return true;
}
#endif

static inline bool translate(mips_t *m, uint32_t va, int acc, uint32_t *pa, bool *cached)
{
#ifdef MIPS_III
    if (m->model.mips3 && (int32_t)va >= 0 && (m->status & 0x04u)) {
        /* ERL=1: kuseg is unmapped and uncached */
        *pa = va;
        *cached = false;
        return true;
    }
#endif
    if ((int32_t)va < 0) {
        if (is_user(m)) {
            address_error(m, va, acc == ACC_STORE);
            return false;
        }
        if (va < 0xC0000000u) {
            *pa = va & 0x1FFFFFFFu;
            *cached = va < 0xA0000000u;
            return true;
        }
    }
#ifdef MIPS_III
    if (m->model.mips3) {
        return tlb3_translate(m, va, acc, pa, cached);
    }
#endif
    return tlb_translate(m, va, acc, pa, cached);
}

/* ---- The caches and the bus ---- */

static inline uint32_t extract(uint32_t w, uint32_t pa, int size)
{
    if (size == 4) {
        return w;
    }
    int sh = (4 - size - (int)(pa & 3)) * 8;
    return (w >> sh) & (size == 1 ? 0xFFu : 0xFFFFu);
}

static inline uint32_t merge(uint32_t w, uint32_t pa, int size, uint32_t v)
{
    int sh = (4 - size - (int)(pa & 3)) * 8;
    uint32_t mask = (size == 1 ? 0xFFu : size == 2 ? 0xFFFFu : 0xFFFFFFu) << sh;
    return (w & ~mask) | ((v << sh) & mask);
}

/* ---- Looking without side effects (the wait-loop skip) ---- */

/* va's physical address: no exception, TS untouched (the recent lookups may
 * gain it: a cache, no state the CPU shows); false where the access would
 * fault, the TLB is shut down or two different entries match */
static bool peek_translate(const mips_t *m, uint32_t va, uint32_t *pa, bool *cached)
{
    if ((int32_t)va < 0) {
        if (is_user(m)) {
            return false;
        }
        if (va < 0xC0000000u) {
            *pa = va & 0x1FFFFFFFu;
            *cached = va < 0xA0000000u;
            return true;
        }
    }
    if (m->status & MIPS_SR_TS) {
        return false;
    }
    uint32_t vpn = va & 0xFFFFF000u, asid = m->entryhi & HI_ASID, lo;
    if (!tlbc_get(m, vpn, asid, &lo)) {
        int e = -1;
        const uint32_t *bucket = tlb_bucket((mips_t *)m, vpn);
        for (int h = 0; h < 2; h++) {
            for (uint32_t b = bucket[h]; b; b &= b - 1) {
                int i = 32 * h + lowest_bit(b);
                if (tlb_match(m, i, vpn, asid)) {
                    if (e >= 0 && (m->tlb[i].hi != m->tlb[e].hi || m->tlb[i].lo != m->tlb[e].lo)) {
                        return false;
                    }
                    e = i;
                }
            }
        }
        if (e < 0) {
            return false;
        }
        lo = m->tlb[e].lo;
        tlbc_put((mips_t *)m, vpn, asid, lo);           /* (a cache of lookups: no state the CPU shows) */
    }
    if (!(lo & MIPS_LO_V)) {
        return false;
    }
    *pa = (lo & 0xFFFFF000u) | (va & 0xFFFu);
    *cached = !(lo & MIPS_LO_N);
    return true;
}

bool mips_peek_translate(const mips_t *m, uint32_t va, uint32_t *pa, bool *cached)
{
    return peek_translate(m, va, pa, cached);
}

bool mips_peek_insn(const mips_t *m, uint32_t va, uint32_t *insn, uint32_t *pa_out)
{
    uint32_t pa;
    bool cached;
    if ((va & 3) || !m->bus.peek || !peek_translate(m, va, &pa, &cached)) {
        return false;
    }
    if (pa_out) {
        *pa_out = pa;
    }
    const mips_cache_t *c = m->icur;
    if (cached && c->w) {
        uint32_t i = (pa >> 2) & c->mask;
        if (c->w[i].tag == (pa | 1)) {
            *insn = c->w[i].data;                       /* (what the CPU runs) */
            return true;
        }
    }
    return m->bus.peek(m->bus.ctx, pa, insn) == 0;
}

bool mips_peek_load(const mips_t *m, uint32_t va, int size, uint32_t *value)
{
    uint32_t pa, w;
    bool cached;
    if ((va & (uint32_t)(size - 1)) || (!m->model.mips3 && (m->status & MIPS_SR_ISC)) || !m->bus.peek ||
        !peek_translate(m, va, &pa, &cached)) {
        return false;
    }
    const mips_cache_t *c = m->dcur;
    if (cached && c->w) {
        /* a hit only: a miss would refill the line, which a skip leaves out */
        uint32_t i = (pa >> 2) & c->mask;
        if (c->w[i].tag != ((pa & ~3u) | 1)) {
            return false;
        }
        w = c->w[i].data;
    } else if (m->bus.peek(m->bus.ctx, pa & ~3u, &w)) {
        return false;
    }
    *value = extract(w, pa, size);
    return true;
}

/* A miss: the block around pa read from memory into the cache */
static bool refill(mips_t *m, mips_cache_t *c, uint32_t pa, bool fetch, uint32_t *word)
{
    uint32_t want = pa & ~3u;
    uint32_t base = pa & ~(c->block * 4 - 1);
#ifdef MIPS_JIT
    /* the bus's RAM read straight (mips.h: a fetch or read there is its
       bytes and ram_read_wait clocks; units of a page at least): the
       interpreter's refills behind the translator, ~5% of the Tab5's core
       1 through the bus's callbacks while a program starts */
    const mips_bus_t *bus = &m->bus;
    if (bus->ram && bus->ram_shift - 12u < 20u && (base >> bus->ram_shift) < bus->ram_units) {
        const uint8_t *u = bus->ram[base >> bus->ram_shift];
        if (u) {
            const uint8_t *p = u + (base & ((1u << bus->ram_shift) - 1));
            for (uint32_t k = 0; k < c->block; k++, p += 4) {
                uint32_t a = base + 4 * k, w;
                memcpy(&w, p, 4);                       /* (host-order words: mips.h's bus `ram`) */
                uint32_t i = (a >> 2) & c->mask;
                c->w[i].tag = a | 1;
                c->w[i].data = w;
                if (a == want) {
                    *word = w;
                }
            }
            m->clk += c->block * bus->ram_read_wait;
            return true;
        }
    }
#endif
    for (uint32_t k = 0; k < c->block; k++) {
        uint32_t a = base + 4 * k, w;
        int err = fetch ? m->bus.fetch(m->bus.ctx, a, &w) : m->bus.read(m->bus.ctx, a, 4, &w);
        if (err) {
            return false;
        }
        uint32_t i = (a >> 2) & c->mask;
        c->w[i].tag = a | 1;
        c->w[i].data = w;
        if (a == want) {
            *word = w;
        }
    }
    return true;
}

static bool fetch(mips_t *m, uint32_t va, uint32_t *insn)
{
    if (va & 3) {
        address_error(m, va, false);
        return false;
    }
    uint32_t pa;
    bool cached;
    if (!translate(m, va, ACC_FETCH, &pa, &cached)) {
        return false;
    }
    mips_cache_t *c = m->icur;
    if (cached && c->w) {
        uint32_t i = (pa >> 2) & c->mask;
        if (c->w[i].tag == (pa | 1)) {
            *insn = c->w[i].data;
            return true;
        }
        uint64_t c0 = m->clk;
        if (refill(m, c, pa, true, insn)) {
            if (m->fetch_hit) {
                m->clk = c0;
            }
            return true;
        }
    } else if (!m->bus.fetch(m->bus.ctx, pa, insn)) {
        return true;
    }
    mips_exception(m, MIPS_EXC_IBE, false);
    return false;
}

/* A load of size bytes at va (aligned by the caller) */
static bool load(mips_t *m, uint32_t va, int size, uint32_t *out)
{
    uint32_t pa;
    bool cached;
    if (!translate(m, va, ACC_LOAD, &pa, &cached)) {
        return false;
    }
    mips_cache_t *c = m->dcur;
    if (!m->model.mips3 && (m->status & MIPS_SR_ISC)) {
        /* isolated: the cache's data whatever its tag; CM says whether it
           would have hit ([R30xx] ch. 5; [R3051] §5) */
        uint32_t w = 0;
        m->status |= MIPS_SR_CM;
        if (c->w) {
            uint32_t i = (pa >> 2) & c->mask;
            w = c->w[i].data;
            if (c->w[i].tag == ((pa & ~3u) | 1)) {
                m->status &= ~MIPS_SR_CM;
            }
        }
        *out = extract(w, pa, size);
        return true;
    }
    if (cached && c->w) {
        uint32_t i = (pa >> 2) & c->mask, w = 0;       /* (refill sets it: its block holds pa; GCC can't tell) */
        if (c->w[i].tag == ((pa & ~3u) | 1)) {
            w = c->w[i].data;
        } else if (!refill(m, c, pa, false, &w)) {
            mips_exception(m, MIPS_EXC_DBE, false);
            return false;
        }
        *out = extract(w, pa, size);
        return true;
    }
    if (m->bus.read(m->bus.ctx, pa, size, out)) {
        mips_exception(m, MIPS_EXC_DBE, false);
        return false;
    }
    return true;
}

/* A store of size bytes (1-4, within a word) at va */
static bool store(mips_t *m, uint32_t va, int size, uint32_t v)
{
    uint32_t pa;
    bool cached;
    if (!translate(m, va, ACC_STORE, &pa, &cached)) {
        return false;
    }
    mips_cache_t *c = m->dcur;
    if (!m->model.mips3 && (m->status & MIPS_SR_ISC)) {
        /* isolated: the cache only, a word written with its tag, a partial
           word invalidating the entry */
        if (c->w) {
            uint32_t i = (pa >> 2) & c->mask;
            if (size == 4) {
                c->w[i].tag = pa | 1;
                c->w[i].data = v;
            } else {
                c->w[i].tag = 0;
            }
        }
        return true;
    }
    if (cached && c->w) {
        /* write-through: a word always updates the cache, a partial word
           only a hit (merged) ([R30xx] ch. 5) */
        uint32_t i = (pa >> 2) & c->mask;
        if (size == 4) {
            c->w[i].tag = pa | 1;
            c->w[i].data = v;
        } else if (c->w[i].tag == ((pa & ~3u) | 1)) {
            c->w[i].data = merge(c->w[i].data, pa, size, v);
        }
    }
    m->bus.write(m->bus.ctx, pa, size, v);
#ifdef MIPS_JIT
    mips_jit_t *j = m->jit;
    if (j && pa < 0x20000000u && (j->code_bits[pa >> 15] & (1u << ((pa >> 12) & 7)))) {
        mips_jit_wrote(m, pa);                          /* (translated code there) */
    }
#endif
    return true;
}

/* ---- CP0 ---- */

uint32_t mips_cp0_read(mips_t *m, int n)
{
    switch (n & 31) {
    case 0: return m->index;
    case 1:
#ifdef MIPS_III
        if (m->model.mips3) {
            uint32_t w = m->wired < 48 ? m->wired : 0;
            uint32_t span = 48u - w;
            return 47u - (uint32_t)((m->clk - m->random_epoch) % span);
        }
#endif
        return mips_random(m) << 8;
    case 2: return m->entrylo;
#ifdef MIPS_III
    case 3: return m->model.mips3 ? m->entrylo1 : 0;
#endif
    case 4: return m->context;
#ifdef MIPS_III
    case 5: return m->model.mips3 ? m->pagemask : 0;
    case 6: return m->model.mips3 ? m->wired : 0;
#endif
    case 8: return m->badvaddr;
#ifdef MIPS_III
    case 9: return m->model.mips3 ? (uint32_t)(m->clk >> 1) : 0;
#endif
    case 10: return m->entryhi;
#ifdef MIPS_III
    case 11: return m->model.mips3 ? m->compare : 0;
#endif
    case 12: return m->status;
    case 13: return (m->cause & ~0xFC00u) | mips_ip_lines(m);
    case 14: return m->epc;
    case 15: return m->model.prid;
#ifdef MIPS_III
    case 16: return m->model.mips3 ? m->config : 0;
    case 17: return m->model.mips3 ? m->lladdr : 0;
    case 30: return m->model.mips3 ? m->errorepc : 0;
#endif
    default: return 0;                  /* reserved */
    }
}

void mips_cp0_write(mips_t *m, int n, uint32_t v)
{
    switch (n & 31) {
    case 0:
#ifdef MIPS_III
        if (m->model.mips3) {
            m->index = (m->index & 0x80000000u) | (v & 0x3Fu);
            break;
        }
#endif
        m->index = (m->index & 0x80000000u) | (v & 0x3F00u);   /* (P is tlbp's) */
        break;
    case 2:
#ifdef MIPS_III
        if (m->model.mips3) {
            m->entrylo = v & 0x3FFFFFFFu;
            break;
        }
#endif
        m->entrylo = v & LO_MASK;
        break;
#ifdef MIPS_III
    case 3:
        if (m->model.mips3) m->entrylo1 = v & 0x3FFFFFFFu;
        break;
#endif
    case 4:
        m->context = (m->context & 0x001FFFFCu) | (v & 0xFFE00000u);
        break;
#ifdef MIPS_III
    case 5:
        if (m->model.mips3) m->pagemask = v & 0x01FFE000u;
        break;
    case 6:
        if (m->model.mips3) m->wired = v & 0x3Fu;
        break;
#endif
    case 10:
#ifdef MIPS_III
        if (m->model.mips3) {
            m->entryhi = v & 0xFFFFE0FFu;
            break;
        }
#endif
        m->entryhi = v & HI_MASK;                       /* (the recent lookups carry their ASID) */
        break;
#ifdef MIPS_III
    case 11:
        if (m->model.mips3) m->compare = v;
        break;
#endif
    case 12: {
        uint32_t s = (m->status & (MIPS_SR_TS | MIPS_SR_PE)) | (v & (SR_WRITABLE | MIPS_SR_CM));
        if (v & MIPS_SR_PE) {
            s &= ~MIPS_SR_PE;           /* (written 1: cleared) */
        }
        m->status = s;
        update_caches(m);
        break;
    }
    case 13:
        m->cause = (m->cause & ~0x300u) | (v & 0x300u);
        break;
#ifdef MIPS_III
    case 14:
        if (m->model.mips3) m->epc = v;
        break;
    case 16:
        if (m->model.mips3) m->config = (m->config & ~0x3Fu) | (v & 0x3Fu);
        break;
    case 30:
        if (m->model.mips3) m->errorepc = v;
        break;
#endif
    default:
        break;                          /* Random, BadVAddr, EPC, PRId: read only */
    }
}

static void tlb_op(mips_t *m, uint32_t fn)
{
#ifdef MIPS_III
    if (m->model.mips3) {
        switch (fn) {
        case 0x01: {                    /* TLBR */
            int e = (int)(m->index & 0x3Fu);
            if (e < 48) {
                m->entryhi = m->tlb3[e].hi;
                m->entrylo = m->tlb3[e].lo0;
                m->entrylo1 = m->tlb3[e].lo1;
                m->pagemask = m->tlb3[e].mask;
            }
            return;
        }
        case 0x02:                      /* TLBWI */
        case 0x06: {                    /* TLBWR */
            int e = fn == 0x02 ? (int)(m->index & 0x3Fu) : (int)mips_cp0_read(m, 1);
            if (e < 48) {
                m->tlb3[e].hi = m->entryhi & 0xFFFFE0FFu;
                m->tlb3[e].lo0 = m->entrylo & 0x3FFFFFFFu;
                m->tlb3[e].lo1 = m->entrylo1 & 0x3FFFFFFFu;
                m->tlb3[e].mask = m->pagemask & 0x01FFE000u;
            }
            return;
        }
        case 0x08: {                    /* TLBP */
            int e = tlb3_search(m, m->entryhi & 0xFFFFE000u, m->entryhi & 0xFFu);
            m->index = e >= 0 ? (uint32_t)e : (m->index | 0x80000000u);
            return;
        }
        default:
            return;
        }
    }
#endif
    switch (fn) {
    case 0x01: {                        /* TLBR */
        int e = (m->index >> 8) & 63;
        m->entryhi = m->tlb[e].hi;
        m->entrylo = m->tlb[e].lo;
        break;
    }
    case 0x02:                          /* TLBWI */
    case 0x06: {                        /* TLBWR */
        int e = fn == 0x02 ? (int)((m->index >> 8) & 63) : (int)mips_random(m);
        m->tlbc_key[tlbc_slot(m->tlb[e].hi & 0xFFFFF000u)] = 1;   /* (its old mapping) */
        tlb_vpn_mark(m, e, false);                                  /* (out of its old VPN's bucket) */
        m->tlb[e].hi = m->entryhi & HI_MASK;
        m->tlb[e].lo = m->entrylo & LO_MASK;
        tlb_vpn_mark(m, e, true);
        m->tlbc_key[tlbc_slot(m->entryhi & 0xFFFFF000u)] = 1;     /* (a duplicate it makes: the full compare) */
        break;
    }
    case 0x08: {                        /* TLBP */
        int e = tlb_search(m, m->entryhi & 0xFFFFF000u, m->entryhi & HI_ASID);
        m->index = e >= 0 ? (uint32_t)e << 8 : (m->index | 0x80000000u);
        break;
    }
    case 0x10:                          /* RFE: pop the KU/IE stack */
        m->status = (m->status & ~0x0Fu) | ((m->status >> 2) & 0x0Fu);
        break;
    default:
        break;                          /* (no RI for COP0's other functions [R3051] §5) */
    }
}

/* ---- One instruction ---- */

static inline bool usable(mips_t *m, int cop)
{
    if (cop == 0) {
        return !is_user(m) || (m->status & MIPS_SR_CU0);
    }
    return (m->status & (MIPS_SR_CU0 << cop)) != 0;
}

static inline bool cond_input(const mips_t *m, int cop)
{
    if (cop == 1 && m->model.fpu) {
        return (m->fcr31 & MIPS_FCR31_C) != 0;
    }
    return (m->cpcond >> cop) & 1;
}

void mips_step(mips_t *m)
{
    if (m->hook) {
        m->hook(m);
    }
    m->exc_taken = false;
    m->nld_reg = 0;

    /* The instruction's fetch first: an interrupt is taken in the ALU stage
       ([R3051] table 5.6), which an instruction reaches only once its fetch
       was translated; so a fetch's TLB miss, address or bus error comes
       before an interrupt at that instruction, and EPC's page is always in
       the TLB when an interrupt handler runs (IRIX 5.3's reads the
       interrupted instruction through k0 on that assumption) */
    uint32_t insn;
    m->clk++;
    if (!fetch(m, m->pc, &insn)) {
        return;
    }

    /* interrupts, between instructions (the fetched one doesn't run) */
    if ((!m->model.mips3 || !(m->status & 6u)) && (m->status & MIPS_SR_IEC) &&
        (((m->cause & 0x300u) | mips_ip_lines(m)) & m->status & MIPS_SR_IM)) {
        mips_exception(m, MIPS_EXC_INT, false);
        return;
    }

    const uint32_t pc = m->pc;
    uint32_t next = m->npc + 4;
    bool branch = false;
    bool annul = false;
    uint32_t rs = RS(insn), rt = RT(insn);
    uint32_t a = m->r[rs], b = m->r[rt];

    switch (OP(insn)) {
    case 0x00:                          /* SPECIAL */
        switch (FN(insn)) {
        case 0x00: W(m, RD(insn), b << SA(insn)); break;                        /* SLL */
        case 0x02: W(m, RD(insn), b >> SA(insn)); break;                        /* SRL */
        case 0x03: W(m, RD(insn), (uint32_t)((int32_t)b >> SA(insn))); break;   /* SRA */
        case 0x04: W(m, RD(insn), b << (a & 31)); break;                        /* SLLV */
        case 0x06: W(m, RD(insn), b >> (a & 31)); break;                        /* SRLV */
        case 0x07: W(m, RD(insn), (uint32_t)((int32_t)b >> (a & 31))); break;   /* SRAV */
        case 0x08:                                                              /* JR */
            next = a;
            branch = true;
            break;
        case 0x09:                                                              /* JALR */
            next = a;
            branch = true;
            W(m, RD(insn), pc + 8);
            break;
        case 0x0C:                                                              /* SYSCALL */
            mips_exception(m, MIPS_EXC_SYS, false);
            return;
        case 0x0D:                                                              /* BREAK */
            mips_exception(m, MIPS_EXC_BP, false);
            return;
#ifdef MIPS_III
        case 0x0F:                                                              /* SYNC */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            break;
#endif
        case 0x10:                                                              /* MFHI */
        case 0x12:                                                              /* MFLO */
            if (m->clk <= m->hilo_ready) {
                m->clk = m->hilo_ready + 1;     /* (interlocked) */
            }
#ifdef MIPS_III
            if (m->model.mips3) {
                W64(m, RD(insn), FN(insn) == 0x10 ? m->hi64 : m->lo64);
                break;
            }
#endif
            W(m, RD(insn), FN(insn) == 0x10 ? m->hi : m->lo);
            break;
        case 0x11:                                                              /* MTHI */
            m->hi = a;
#ifdef MIPS_III
            m->hi64 = R64(m, rs);
#endif
            break;
        case 0x13:                                                              /* MTLO */
            m->lo = a;
#ifdef MIPS_III
            m->lo64 = R64(m, rs);
#endif
            break;
#ifdef MIPS_III
        case 0x14:                                                              /* DSLLV */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rt) << (a & 63));
            break;
        case 0x16:                                                              /* DSRLV */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rt) >> (a & 63));
            break;
        case 0x17:                                                              /* DSRAV */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), (uint64_t)((int64_t)R64(m, rt) >> (a & 63)));
            break;
#endif
        case 0x18: {                                                            /* MULT */
            int64_t p = (int64_t)(int32_t)a * (int32_t)b;
            m->hi = (uint32_t)((uint64_t)p >> 32);
            m->lo = (uint32_t)p;
#ifdef MIPS_III
            m->hi64 = (uint64_t)(int64_t)(int32_t)m->hi;
            m->lo64 = (uint64_t)(int64_t)(int32_t)m->lo;
#endif
            m->hilo_ready = m->clk + LAT_MULT;
            break;
        }
        case 0x19: {                                                            /* MULTU */
            uint64_t p = (uint64_t)a * b;
            m->hi = (uint32_t)(p >> 32);
            m->lo = (uint32_t)p;
#ifdef MIPS_III
            m->hi64 = (uint64_t)(int64_t)(int32_t)m->hi;
            m->lo64 = (uint64_t)(int64_t)(int32_t)m->lo;
#endif
            m->hilo_ready = m->clk + LAT_MULT;
            break;
        }
        case 0x1A:                                                              /* DIV */
            /* by zero and 0x80000000 / -1: undefined [R30xx]; the R3000A's
               results (docs/hardware.md) */
            if (b == 0) {
                m->lo = (int32_t)a >= 0 ? 0xFFFFFFFFu : 1;
                m->hi = a;
            } else if (a == 0x80000000u && b == 0xFFFFFFFFu) {
                m->lo = 0x80000000u;
                m->hi = 0;
            } else {
                m->lo = (uint32_t)((int32_t)a / (int32_t)b);
                m->hi = (uint32_t)((int32_t)a % (int32_t)b);
            }
#ifdef MIPS_III
            m->hi64 = (uint64_t)(int64_t)(int32_t)m->hi;
            m->lo64 = (uint64_t)(int64_t)(int32_t)m->lo;
#endif
            m->hilo_ready = m->clk + LAT_DIV;
            break;
        case 0x1B:                                                              /* DIVU */
            if (b == 0) {
                m->lo = 0xFFFFFFFFu;
                m->hi = a;
            } else {
                m->lo = a / b;
                m->hi = a % b;
            }
#ifdef MIPS_III
            m->hi64 = (uint64_t)(int64_t)(int32_t)m->hi;
            m->lo64 = (uint64_t)(int64_t)(int32_t)m->lo;
#endif
            m->hilo_ready = m->clk + LAT_DIV;
            break;
#ifdef MIPS_III
        case 0x1C: {                                                            /* DMULT */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            smul64_128((int64_t)R64(m, rs), (int64_t)R64(m, rt), &m->hi64, &m->lo64);
            m->hi = (uint32_t)m->hi64;
            m->lo = (uint32_t)m->lo64;
            m->hilo_ready = m->clk + LAT_MULT;
            break;
        }
        case 0x1D: {                                                            /* DMULTU */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            umul64_128(R64(m, rs), R64(m, rt), &m->hi64, &m->lo64);
            m->hi = (uint32_t)m->hi64;
            m->lo = (uint32_t)m->lo64;
            m->hilo_ready = m->clk + LAT_MULT;
            break;
        }
        case 0x1E: {                                                            /* DDIV */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            int64_t x = (int64_t)R64(m, rs), y = (int64_t)R64(m, rt);
            if (y == 0) {
                m->lo64 = x >= 0 ? UINT64_MAX : 1;
                m->hi64 = (uint64_t)x;
            } else if ((uint64_t)x == 0x8000000000000000ull && y == -1) {
                m->lo64 = 0x8000000000000000ull;
                m->hi64 = 0;
            } else {
                m->lo64 = (uint64_t)(x / y);
                m->hi64 = (uint64_t)(x % y);
            }
            m->hi = (uint32_t)m->hi64;
            m->lo = (uint32_t)m->lo64;
            m->hilo_ready = m->clk + LAT_DIV;
            break;
        }
        case 0x1F: {                                                            /* DDIVU */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            uint64_t x = R64(m, rs), y = R64(m, rt);
            if (y == 0) {
                m->lo64 = UINT64_MAX;
                m->hi64 = x;
            } else {
                m->lo64 = x / y;
                m->hi64 = x % y;
            }
            m->hi = (uint32_t)m->hi64;
            m->lo = (uint32_t)m->lo64;
            m->hilo_ready = m->clk + LAT_DIV;
            break;
        }
#endif
        case 0x20: {                                                            /* ADD */
            uint32_t s = a + b;
            if (~(a ^ b) & (a ^ s) & 0x80000000u) {
                mips_exception(m, MIPS_EXC_OV, false);
                return;
            }
            W(m, RD(insn), s);
            break;
        }
        case 0x21: W(m, RD(insn), a + b); break;                                /* ADDU */
        case 0x22: {                                                            /* SUB */
            uint32_t s = a - b;
            if ((a ^ b) & (a ^ s) & 0x80000000u) {
                mips_exception(m, MIPS_EXC_OV, false);
                return;
            }
            W(m, RD(insn), s);
            break;
        }
        case 0x23: W(m, RD(insn), a - b); break;                                /* SUBU */
        case 0x24:                                                              /* AND */
#ifdef MIPS_III
            if (m->model.mips3) { W64(m, RD(insn), R64(m, rs) & R64(m, rt)); break; }
#endif
            W(m, RD(insn), a & b);
            break;
        case 0x25:                                                              /* OR */
#ifdef MIPS_III
            if (m->model.mips3) { W64(m, RD(insn), R64(m, rs) | R64(m, rt)); break; }
#endif
            W(m, RD(insn), a | b);
            break;
        case 0x26:                                                              /* XOR */
#ifdef MIPS_III
            if (m->model.mips3) { W64(m, RD(insn), R64(m, rs) ^ R64(m, rt)); break; }
#endif
            W(m, RD(insn), a ^ b);
            break;
        case 0x27:                                                              /* NOR */
#ifdef MIPS_III
            if (m->model.mips3) { W64(m, RD(insn), ~(R64(m, rs) | R64(m, rt))); break; }
#endif
            W(m, RD(insn), ~(a | b));
            break;
        case 0x2A:                                                              /* SLT */
#ifdef MIPS_III
            if (m->model.mips3) { W64(m, RD(insn), (int64_t)R64(m, rs) < (int64_t)R64(m, rt)); break; }
#endif
            W(m, RD(insn), (int32_t)a < (int32_t)b);
            break;
        case 0x2B:                                                              /* SLTU */
#ifdef MIPS_III
            if (m->model.mips3) { W64(m, RD(insn), R64(m, rs) < R64(m, rt)); break; }
#endif
            W(m, RD(insn), a < b);
            break;
#ifdef MIPS_III
        case 0x2C: {                                                            /* DADD */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            uint64_t x = R64(m, rs), y = R64(m, rt), s = x + y;
            if (~(x ^ y) & (x ^ s) & 0x8000000000000000ull) {
                mips_exception(m, MIPS_EXC_OV, false);
                return;
            }
            W64(m, RD(insn), s);
            break;
        }
        case 0x2D:                                                              /* DADDU */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rs) + R64(m, rt));
            break;
        case 0x2E: {                                                            /* DSUB */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            uint64_t x = R64(m, rs), y = R64(m, rt), s = x - y;
            if ((x ^ y) & (x ^ s) & 0x8000000000000000ull) {
                mips_exception(m, MIPS_EXC_OV, false);
                return;
            }
            W64(m, RD(insn), s);
            break;
        }
        case 0x2F:                                                              /* DSUBU */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rs) - R64(m, rt));
            break;
        case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x36: {     /* TGE, TGEU, TLT, TLTU, TEQ, TNE */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            uint64_t x = R64(m, rs), y = R64(m, rt);
            bool hit = FN(insn) == 0x30 ? (int64_t)x >= (int64_t)y :
                       FN(insn) == 0x31 ? x >= y :
                       FN(insn) == 0x32 ? (int64_t)x < (int64_t)y :
                       FN(insn) == 0x33 ? x < y :
                       FN(insn) == 0x34 ? x == y : x != y;
            if (hit) { mips_exception(m, MIPS_EXC_TR, false); return; }
            break;
        }
        case 0x38:                                                              /* DSLL */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rt) << SA(insn));
            break;
        case 0x3A:                                                              /* DSRL */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rt) >> SA(insn));
            break;
        case 0x3B:                                                              /* DSRA */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), (uint64_t)((int64_t)R64(m, rt) >> SA(insn)));
            break;
        case 0x3C:                                                              /* DSLL32 */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rt) << (SA(insn) + 32));
            break;
        case 0x3E:                                                              /* DSRL32 */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), R64(m, rt) >> (SA(insn) + 32));
            break;
        case 0x3F:                                                              /* DSRA32 */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, RD(insn), (uint64_t)((int64_t)R64(m, rt) >> (SA(insn) + 32)));
            break;
#endif
        default:
            mips_exception(m, MIPS_EXC_RI, false);
            return;
        }
        break;

    case 0x01: {                        /* REGIMM: BLTZ, BGEZ, BLTZAL, BGEZAL (+ MIPS II/III likely & traps) */
#ifdef MIPS_III
        if (m->model.mips3 && (rt & 0x18) == 0x08) {                            /* TGEI, TGEIU, TLTI, TLTIU, TEQI, TNEI */
            uint64_t x = R64(m, rs), y = (uint64_t)(int64_t)(int16_t)insn;
            bool hit = rt == 0x08 ? (int64_t)x >= (int64_t)y :
                       rt == 0x09 ? x >= y :
                       rt == 0x0A ? (int64_t)x < (int64_t)y :
                       rt == 0x0B ? x < y :
                       rt == 0x0C ? x == y :
                       rt == 0x0E ? x != y : false;
            if (hit) { mips_exception(m, MIPS_EXC_TR, false); return; }
            break;
        }
#endif
        bool taken =
#ifdef MIPS_III
            m->model.mips3 ? ((rt & 1) ? (int64_t)R64(m, rs) >= 0 : (int64_t)R64(m, rs) < 0) :
#endif
            ((rt & 1) ? (int32_t)a >= 0 : (int32_t)a < 0);
        branch = true;
        if (taken) {
            next = pc + 4 + (SIMM(insn) << 2);
        }
#ifdef MIPS_III
        else if (m->model.mips3 && (rt & 0x02)) {
            annul = true;                                                       /* BLTZL, BGEZL, BLTZALL, BGEZALL */
        }
#endif
        if ((rt & 0x1C) == 0x10) {
            W(m, 31, pc + 8);
        }
        break;
    }
    case 0x02:                          /* J */
        next = ((pc + 4) & 0xF0000000u) | ((insn & 0x03FFFFFFu) << 2);
        branch = true;
        break;
    case 0x03:                          /* JAL */
        next = ((pc + 4) & 0xF0000000u) | ((insn & 0x03FFFFFFu) << 2);
        branch = true;
        W(m, 31, pc + 8);
        break;
    case 0x04:                          /* BEQ */
        branch = true;
        if (
#ifdef MIPS_III
            m->model.mips3 ? (R64(m, rs) == R64(m, rt)) :
#endif
            (a == b)) {
            next = pc + 4 + (SIMM(insn) << 2);
        }
        break;
    case 0x05:                          /* BNE */
        branch = true;
        if (
#ifdef MIPS_III
            m->model.mips3 ? (R64(m, rs) != R64(m, rt)) :
#endif
            (a != b)) {
            next = pc + 4 + (SIMM(insn) << 2);
        }
        break;
    case 0x06:                          /* BLEZ */
        branch = true;
        if (
#ifdef MIPS_III
            m->model.mips3 ? ((int64_t)R64(m, rs) <= 0) :
#endif
            ((int32_t)a <= 0)) {
            next = pc + 4 + (SIMM(insn) << 2);
        }
        break;
    case 0x07:                          /* BGTZ */
        branch = true;
        if (
#ifdef MIPS_III
            m->model.mips3 ? ((int64_t)R64(m, rs) > 0) :
#endif
            ((int32_t)a > 0)) {
            next = pc + 4 + (SIMM(insn) << 2);
        }
        break;
    case 0x08: {                        /* ADDI */
        uint32_t i = SIMM(insn), s = a + i;
        if (~(a ^ i) & (a ^ s) & 0x80000000u) {
            mips_exception(m, MIPS_EXC_OV, false);
            return;
        }
        W(m, rt, s);
        break;
    }
    case 0x09: W(m, rt, a + SIMM(insn)); break;                         /* ADDIU */
    case 0x0A:                                                          /* SLTI */
#ifdef MIPS_III
        if (m->model.mips3) { W64(m, rt, (int64_t)R64(m, rs) < (int64_t)(int16_t)insn); break; }
#endif
        W(m, rt, (int32_t)a < (int32_t)SIMM(insn));
        break;
    case 0x0B:                                                          /* SLTIU */
#ifdef MIPS_III
        if (m->model.mips3) { W64(m, rt, R64(m, rs) < (uint64_t)(int64_t)(int16_t)insn); break; }
#endif
        W(m, rt, a < SIMM(insn));
        break;
    case 0x0C:                                                          /* ANDI */
#ifdef MIPS_III
        if (m->model.mips3) { W64(m, rt, R64(m, rs) & (uint64_t)UIMM(insn)); break; }
#endif
        W(m, rt, a & UIMM(insn));
        break;
    case 0x0D:                                                          /* ORI */
#ifdef MIPS_III
        if (m->model.mips3) { W64(m, rt, R64(m, rs) | (uint64_t)UIMM(insn)); break; }
#endif
        W(m, rt, a | UIMM(insn));
        break;
    case 0x0E:                                                          /* XORI */
#ifdef MIPS_III
        if (m->model.mips3) { W64(m, rt, R64(m, rs) ^ (uint64_t)UIMM(insn)); break; }
#endif
        W(m, rt, a ^ UIMM(insn));
        break;
    case 0x0F: W(m, rt, UIMM(insn) << 16); break;                       /* LUI */

    case 0x10:                          /* COP0 */
        if (!usable(m, 0)) {
            unusable(m, 0);
            return;
        }
        switch (rs) {
        case 0x00: delayed(m, (int)rt, mips_cp0_read(m, (int)RD(insn))); break;    /* MFC0 */
#ifdef MIPS_III
        case 0x01:                                                                 /* DMFC0 */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            W64(m, rt, (uint64_t)(int64_t)(int32_t)mips_cp0_read(m, (int)RD(insn)));
            break;
#endif
        case 0x02: delayed(m, (int)rt, 0); break;                                  /* CFC0 */
        case 0x04: mips_cp0_write(m, (int)RD(insn), b); break;                     /* MTC0 */
#ifdef MIPS_III
        case 0x05:                                                                 /* DMTC0 */
            if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
            mips_cp0_write(m, (int)RD(insn), (uint32_t)R64(m, rt));
            break;
#endif
        case 0x06: break;                                                          /* CTC0 */
        case 0x08:                                                                 /* BC0F, BC0T */
            branch = true;
            if (cond_input(m, 0) == (rt & 1)) {
                next = pc + 4 + (SIMM(insn) << 2);
            }
            break;
        default:
            if (rs & 0x10) {
#ifdef MIPS_III
                if (m->model.mips3 && FN(insn) == 0x18) {                       /* ERET */
                    uint32_t target = (m->status & 0x04u) ? m->errorepc : m->epc;
                    m->status &= (m->status & 0x04u) ? ~0x04u : ~0x02u;
                    m->llbit = false;
                    m->pc = target;
                    m->npc = target + 4;
                    m->delay = false;
                    m->insns++;
                    return;
                }
#endif
                tlb_op(m, FN(insn));
            }
            break;
        }
        break;

    case 0x11:                          /* COP1 */
    case 0x12:                          /* COP2 */
    case 0x13: {                        /* COP3 */
        int cop = OP(insn) & 3;
        if (!usable(m, cop)) {
            unusable(m, cop);
            return;
        }
        if (rs == 0x08) {               /* BCzF, BCzT */
            branch = true;
            if (cond_input(m, cop) == (rt & 1)) {
                next = pc + 4 + (SIMM(insn) << 2);
            }
        } else if (cop == 1 && m->model.fpu) {
            mips_fpu_cop1(m, insn);
            if (m->exc_taken) {
                return;
            }
        } else if (rs == 0x00 || rs == 0x02) {
            delayed(m, (int)rt, 0);     /* MFCz, CFCz with no coprocessor: FCR0's 0 says "none" */
        }
        break;
    }

    case 0x20: {                        /* LB */
        uint32_t v;
        if (!load(m, a + SIMM(insn), 1, &v)) {
            return;
        }
        delayed(m, (int)rt, (uint32_t)(int32_t)(int8_t)v);
        break;
    }
    case 0x21:                          /* LH */
    case 0x25: {                        /* LHU */
        uint32_t va = a + SIMM(insn), v;
        if (va & 1) {
            address_error(m, va, false);
            return;
        }
        if (!load(m, va, 2, &v)) {
            return;
        }
        delayed(m, (int)rt, OP(insn) == 0x21 ? (uint32_t)(int32_t)(int16_t)v : v);
        break;
    }
    case 0x22:                          /* LWL */
    case 0x26: {                        /* LWR */
        uint32_t va = a + SIMM(insn), w;
        if (!load(m, va & ~3u, 4, &w)) {
            return;
        }
        uint32_t old = (rt && m->ld_reg == rt) ? m->ld_val : b;     /* (merges with a load in flight) */
        uint32_t k = va & 3, v;
        if (OP(insn) == 0x22) {
            v = k ? (w << (8 * k)) | (old & ((1u << (8 * k)) - 1)) : w;
        } else {
            uint32_t sh = 8 * (3 - k);
            v = sh ? (w >> sh) | (old & ~(0xFFFFFFFFu >> sh)) : w;
        }
        delayed(m, (int)rt, v);
        break;
    }
    case 0x23: {                        /* LW */
        uint32_t va = a + SIMM(insn), v;
        if (va & 3) {
            address_error(m, va, false);
            return;
        }
        if (!load(m, va, 4, &v)) {
            return;
        }
        delayed(m, (int)rt, v);
        break;
    }
    case 0x24: {                        /* LBU */
        uint32_t v;
        if (!load(m, a + SIMM(insn), 1, &v)) {
            return;
        }
        delayed(m, (int)rt, v);
        break;
    }
    case 0x28:                          /* SB */
        if (!store(m, a + SIMM(insn), 1, b & 0xFF)) {
            return;
        }
        break;
    case 0x29: {                        /* SH */
        uint32_t va = a + SIMM(insn);
        if (va & 1) {
            address_error(m, va, true);
            return;
        }
        if (!store(m, va, 2, b & 0xFFFF)) {
            return;
        }
        break;
    }
    case 0x2A: {                        /* SWL: rt's high bytes from va to its word's end */
        uint32_t va = a + SIMM(insn), k = va & 3;
        if (!store(m, va, 4 - (int)k, b >> (8 * k))) {
            return;
        }
        break;
    }
    case 0x2B: {                        /* SW */
        uint32_t va = a + SIMM(insn);
        if (va & 3) {
            address_error(m, va, true);
            return;
        }
        if (!store(m, va, 4, b)) {
            return;
        }
        break;
    }
    case 0x2E: {                        /* SWR: rt's low bytes from its word's start to va */
        uint32_t va = a + SIMM(insn), k = va & 3;
        uint32_t v = k == 3 ? b : b & ((1u << (8 * (k + 1))) - 1);
        if (!store(m, va & ~3u, (int)k + 1, v)) {
            return;
        }
        break;
    }

    case 0x30:                          /* LWC0 (MIPS I) / LL (MIPS III) */
#ifdef MIPS_III
        if (m->model.mips3) {
            uint32_t va = a + SIMM(insn), pa, v;
            bool cached;
            if (va & 3) { address_error(m, va, false); return; }
            if (!translate(m, va, ACC_LOAD, &pa, &cached)) { return; }
            if (!load(m, va, 4, &v)) { return; }
            W64(m, rt, (uint64_t)(int64_t)(int32_t)v);
            m->lladdr = pa >> 4;
            m->llbit = true;
            break;
        }
#endif
        /* fall through */
    case 0x31:
    case 0x32:
    case 0x33: {
        int cop = OP(insn) & 3;
        uint32_t va = a + SIMM(insn), v;
        if (!usable(m, cop)) {
            unusable(m, cop);
            return;
        }
        if (va & 3) {
            address_error(m, va, false);
            return;
        }
        if (!load(m, va, 4, &v)) {
            return;
        }
        if (cop == 1 && m->model.fpu) {
            /* (an FP load's delay isn't interlocked; using the register
               next is invalid [R30xx] ch. 8: written now) */
            m->fpr[rt] = v;
        }
        break;
    }
    case 0x38:                          /* SWC0 (MIPS I) / SC (MIPS III) */
#ifdef MIPS_III
        if (m->model.mips3) {
            uint32_t va = a + SIMM(insn);
            if (va & 3) { address_error(m, va, true); return; }
            if (m->llbit) {
                if (!store(m, va, 4, b)) { return; }
                W64(m, rt, 1);
                m->llbit = false;
            } else {
                W64(m, rt, 0);
            }
            break;
        }
#endif
        /* fall through */
    case 0x39:
    case 0x3A:
    case 0x3B: {
        int cop = OP(insn) & 3;
        uint32_t va = a + SIMM(insn);
        if (!usable(m, cop)) {
            unusable(m, cop);
            return;
        }
        if (va & 3) {
            address_error(m, va, true);
            return;
        }
        if (cop == 1 && m->model.fpu) {
            if (m->clk <= m->fpu_ready) {
                m->clk = m->fpu_ready + 1;
            }
            if (!store(m, va, 4, m->fpr[rt])) {
                return;
            }
        } else {
            /* no coprocessor drives the data: our reading, nothing stored;
               the address's exceptions as for SW */
            uint32_t pa;
            bool cached;
            if (!translate(m, va, ACC_STORE, &pa, &cached)) {
                return;
            }
        }
        break;
    }

#ifdef MIPS_III
    case 0x14: case 0x15: case 0x16: case 0x17: {                               /* BEQL, BNEL, BLEZL, BGTZL */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint64_t x = R64(m, rs), y = R64(m, rt);
        bool taken = OP(insn) == 0x14 ? x == y :
                     OP(insn) == 0x15 ? x != y :
                     OP(insn) == 0x16 ? (int64_t)x <= 0 : (int64_t)x > 0;
        if (taken) {
            branch = true;
            next = pc + 4 + (SIMM(insn) << 2);
        } else {
            annul = true;
        }
        break;
    }
    case 0x18: {                                                                /* DADDI */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint64_t x = R64(m, rs), y = (uint64_t)(int64_t)(int16_t)insn, s = x + y;
        if (~(x ^ y) & (x ^ s) & 0x8000000000000000ull) {
            mips_exception(m, MIPS_EXC_OV, false);
            return;
        }
        W64(m, rt, s);
        break;
    }
    case 0x19:                                                                  /* DADDIU */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        W64(m, rt, R64(m, rs) + (uint64_t)(int64_t)(int16_t)insn);
        break;
    case 0x1A: case 0x1B: {                                                     /* LDL, LDR */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn), base = va & ~7u, hi = 0, lo = 0;
        if (!load(m, base, 4, &hi) || !load(m, base + 4, 4, &lo)) { return; }
        uint64_t dw = ((uint64_t)hi << 32) | lo, old = R64(m, rt);
        unsigned k = va & 7u;
        uint64_t v;
        if (OP(insn) == 0x1A) {
            v = k ? (dw << (8 * k)) | (old & ((1ull << (8 * k)) - 1)) : dw;
        } else {
            unsigned sh = 8 * (7 - k);
            v = sh ? (dw >> sh) | (old & ~(UINT64_MAX >> sh)) : dw;
        }
        W64(m, rt, v);
        break;
    }
    case 0x27: {                                                                /* LWU */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn), v;
        if (va & 3) { address_error(m, va, false); return; }
        if (!load(m, va, 4, &v)) { return; }
        W64(m, rt, (uint64_t)v);
        break;
    }
    case 0x2C: case 0x2D: {                                                     /* SDL, SDR */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn), base = va & ~7u, hi = 0, lo = 0;
        if (!load(m, base, 4, &hi) || !load(m, base + 4, 4, &lo)) { return; }
        uint64_t mem = ((uint64_t)hi << 32) | lo, val = R64(m, rt);
        unsigned k = va & 7u;
        uint64_t out;
        if (OP(insn) == 0x2C) {
            unsigned sh = 8 * k;
            out = sh ? (mem & ~(UINT64_MAX >> sh)) | (val >> sh) : val;
        } else {
            unsigned sh = 8 * (7 - k);
            out = sh ? (mem & ((1ull << sh) - 1)) | (val << sh) : val;
        }
        if (!store(m, base, 4, (uint32_t)(out >> 32)) || !store(m, base + 4, 4, (uint32_t)out)) { return; }
        break;
    }
    case 0x2F:                                                                  /* CACHE */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        break;
    case 0x34: {                                                                /* LLD */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn), pa, hi = 0, lo = 0;
        bool cached;
        if (va & 7) { address_error(m, va, false); return; }
        if (!translate(m, va, ACC_LOAD, &pa, &cached)) { return; }
        if (!load(m, va, 4, &hi) || !load(m, va + 4, 4, &lo)) { return; }
        W64(m, rt, ((uint64_t)hi << 32) | lo);
        m->lladdr = pa >> 4;
        m->llbit = true;
        break;
    }
    case 0x35: {                                                                /* LDC1 */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        if (!usable(m, 1)) { unusable(m, 1); return; }
        uint32_t va = a + SIMM(insn), hi = 0, lo = 0;
        if (va & 7) { address_error(m, va, false); return; }
        if (!load(m, va, 4, &hi) || !load(m, va + 4, 4, &lo)) { return; }
        if (m->model.fpu) { m->fpr[rt & 30] = lo; m->fpr[(rt & 30) | 1] = hi; }
        break;
    }
    case 0x37: {                                                                /* LD */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn), hi = 0, lo = 0;
        if (va & 7) { address_error(m, va, false); return; }
        if (!load(m, va, 4, &hi) || !load(m, va + 4, 4, &lo)) { return; }
        W64(m, rt, ((uint64_t)hi << 32) | lo);
        break;
    }
    case 0x3C: {                                                                /* SCD */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn);
        if (va & 7) { address_error(m, va, true); return; }
        if (m->llbit) {
            uint64_t val = R64(m, rt);
            if (!store(m, va, 4, (uint32_t)(val >> 32)) || !store(m, va + 4, 4, (uint32_t)val)) { return; }
            W64(m, rt, 1);
            m->llbit = false;
        } else {
            W64(m, rt, 0);
        }
        break;
    }
    case 0x3D: {                                                                /* SDC1 */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        if (!usable(m, 1)) { unusable(m, 1); return; }
        uint32_t va = a + SIMM(insn);
        if (va & 7) { address_error(m, va, true); return; }
        if (m->model.fpu) {
            if (!store(m, va, 4, m->fpr[(rt & 30) | 1]) || !store(m, va + 4, 4, m->fpr[rt & 30])) { return; }
        }
        break;
    }
    case 0x3F: {                                                                /* SD */
        if (!m->model.mips3) { mips_exception(m, MIPS_EXC_RI, false); return; }
        uint32_t va = a + SIMM(insn);
        if (va & 7) { address_error(m, va, true); return; }
        uint64_t v = R64(m, rt);
        if (!store(m, va, 4, (uint32_t)(v >> 32)) || !store(m, va + 4, 4, (uint32_t)v)) { return; }
        break;
    }
#endif
    default:
        mips_exception(m, MIPS_EXC_RI, false);
        return;
    }

    /* the load in flight from the instruction before reaches its register;
       this one's goes in flight */
    if (m->ld_reg) {
        m->r[m->ld_reg] = m->ld_val;
    }
    m->ld_reg = m->nld_reg;
    m->ld_val = m->nld_val;
    if (annul) {
        m->pc = pc + 8;
        m->npc = pc + 12;
        m->delay = false;
    } else {
        m->pc = m->npc;
        m->npc = next;
        m->delay = branch;
#ifdef MIPS_III
        if (m->model.mips3 && branch && next != m->pc + 4) {
            m->clk += 2;                /* R4000 superpipeline taken-branch latency */
        }
#endif
    }
    m->insns++;
}

#ifdef MIPS_JIT
/* ---- What translated code calls (mips_jit.h) ---- */

static inline void jit_at(mips_t *m, uint32_t pcd)
{
    m->exc_taken = false;
    m->pc = pcd & ~3u;
    m->delay = (pcd & 1) != 0;
}

uint32_t mips_jit_lb(mips_t *m, uint32_t va, uint32_t pcd)
{
    uint32_t v = 0;
    jit_at(m, pcd);
    load(m, va, 1, &v);
    return (uint32_t)(int32_t)(int8_t)v;
}

uint32_t mips_jit_lbu(mips_t *m, uint32_t va, uint32_t pcd)
{
    uint32_t v = 0;
    jit_at(m, pcd);
    load(m, va, 1, &v);
    return v;
}

uint32_t mips_jit_lh(mips_t *m, uint32_t va, uint32_t pcd)
{
    uint32_t v = 0;
    jit_at(m, pcd);
    if (va & 1) {
        address_error(m, va, false);
        return 0;
    }
    load(m, va, 2, &v);
    return (uint32_t)(int32_t)(int16_t)v;
}

uint32_t mips_jit_lhu(mips_t *m, uint32_t va, uint32_t pcd)
{
    uint32_t v = 0;
    jit_at(m, pcd);
    if (va & 1) {
        address_error(m, va, false);
        return 0;
    }
    load(m, va, 2, &v);
    return v;
}

uint32_t mips_jit_lw(mips_t *m, uint32_t va, uint32_t pcd)
{
    uint32_t v = 0;
    jit_at(m, pcd);
    if (va & 3) {
        address_error(m, va, false);
        return 0;
    }
    load(m, va, 4, &v);
    return v;
}

/* LWL/LWR merge with the register, or with a load in flight to it (the
   interpreter's rule) */
static uint32_t lwlr(mips_t *m, uint32_t va, uint32_t pcd, uint32_t rt, bool left)
{
    uint32_t w;
    jit_at(m, pcd);
    if (!load(m, va & ~3u, 4, &w)) {
        return 0;
    }
    rt &= 31;
    uint32_t old = (rt && m->ld_reg == rt) ? m->ld_val : m->r[rt];
    uint32_t k = va & 3;
    if (left) {
        return k ? (w << (8 * k)) | (old & ((1u << (8 * k)) - 1)) : w;
    }
    uint32_t sh = 8 * (3 - k);
    return sh ? (w >> sh) | (old & ~(0xFFFFFFFFu >> sh)) : w;
}

uint32_t mips_jit_lwl(mips_t *m, uint32_t va, uint32_t pcd, uint32_t rt) { return lwlr(m, va, pcd, rt, true); }
uint32_t mips_jit_lwr(mips_t *m, uint32_t va, uint32_t pcd, uint32_t rt) { return lwlr(m, va, pcd, rt, false); }

uint32_t mips_jit_sb(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd)
{
    jit_at(m, pcd);
    store(m, va, 1, v & 0xFF);
    return 0;
}

uint32_t mips_jit_sh(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd)
{
    jit_at(m, pcd);
    if (va & 1) {
        address_error(m, va, true);
    } else {
        store(m, va, 2, v & 0xFFFF);
    }
    return 0;
}

uint32_t mips_jit_sw(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd)
{
    jit_at(m, pcd);
    if (va & 3) {
        address_error(m, va, true);
    } else {
        store(m, va, 4, v);
    }
    return 0;
}

uint32_t mips_jit_swl(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd)
{
    uint32_t k = va & 3;
    jit_at(m, pcd);
    store(m, va, 4 - (int)k, v >> (8 * k));
    return 0;
}

uint32_t mips_jit_swr(mips_t *m, uint32_t va, uint32_t v, uint32_t pcd)
{
    uint32_t k = va & 3;
    jit_at(m, pcd);
    store(m, va & ~3u, (int)k + 1, k == 3 ? v : v & ((1u << (8 * (k + 1))) - 1));
    return 0;
}

uint32_t mips_jit_hilo_wait(mips_t *m)
{
    if (m->clk <= m->hilo_ready) {
        m->clk = m->hilo_ready + 1;
    }
    return 0;
}

uint32_t mips_jit_raise(mips_t *m, uint32_t code, uint32_t pcd)
{
    jit_at(m, pcd);
    mips_exception(m, (int)code, false);
    return 0;
}

bool mips_jit_fetch_pa(const mips_t *m, uint32_t va, uint32_t *pa, bool *cached)
{
    return peek_translate(m, va, pa, cached);
}

void mips_jit_cop0(mips_t *m, uint32_t fn)
{
    tlb_op(m, fn);
}
#endif

uint64_t mips_run(mips_t *m, uint64_t until)
{
    uint64_t before = m->insns;
    m->until = until;
#ifdef MIPS_JIT
    if (m->jit && m->jit_on && !m->hook) {
        mips_jit_run(m);
        return m->insns - before;
    }
#endif
    if (m->wait_skip && m->bus.peek) {
        unsigned tick = 0;
        while (m->clk < m->until) {
            mips_step(m);
            if (++tick >= MIPS_WAIT_EVERY) {
                tick = mips_wait_check(m) < 0 ? MIPS_WAIT_EVERY - 1 : 0;
            }
        }
    } else {
        while (m->clk < m->until) {
            mips_step(m);
        }
    }
    return m->insns - before;
}
