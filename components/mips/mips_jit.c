/*
 * The translating core's block cache and dispatcher (mips_jit.h,
 * docs/jit-design-2026-12-06.md). Built with MIPS_JIT only.
 *
 * mips_run() comes here while the translator is on: between blocks the
 * interrupts, the slice's end, the caches' isolation and a delay slot left
 * by the interpreter are looked at; a PC with a block for its VA and PA
 * runs it (and is linked to the exit it came from, or, after a JR or JALR
 * whose target the indirect jumps' table didn't give, put in the table);
 * one without counts its runs (a PC reached by a jump: the
 * interpreter goes on to the next jump before asking again) and is
 * translated once hot. A load left in flight by a block (one in a branch's
 * delay slot) is committed before the next block unless that block's
 * first instruction reads its register: then the interpreter runs that
 * instruction.
 *
 * A store into a page translated code came from (the CPU's, mips.c's
 * store(); a DMA's, mips_jit_invalidate()) drops the page's blocks; a full
 * arena, too many blocks or a new memory map drop everything. A block that
 * was running finishes (its code stays until everything is dropped, which
 * happens only here, between blocks).
 */
#ifdef MIPS_JIT
#include <stdio.h>
#include <string.h>
#include "mips_jit.h"

#define S2_REG  18                                      /* (rv.h's S2: a linked slot's addi s2, s2, done) */

#ifdef ESP_PLATFORM
#include "hal/cache_ll.h"
#include "esp_private/esp_cache_private.h"
#else
uint32_t rvsim_call2(uint32_t entry, uint32_t a0, uint32_t a1);
void rvsim_arena(const void *base, size_t size);
#endif

static void sync_code(void *p, size_t n);

static inline uint32_t hash_va(uint32_t va)
{
    return (va >> 2) * 2654435761u >> 18;               /* (14 bits: JIT_HASH) */
}

static inline uint32_t hash_page(uint32_t pa)
{
    return (pa >> 12) * 2654435761u >> 18;
}

uint32_t mips_jit_state_bytes(void)
{
    return (uint32_t)(sizeof(mips_jit_t) + JIT_BLOCKS * sizeof(jit_block_t));
}

static void flush_all(mips_jit_t *j)
{
    j->top = j->code0;
    j->lim = j->rt_lo;
    j->nblocks = 0;
    j->flush_pending = false;
    memset(j->hash, 0, sizeof(j->hash));
    memset(j->pages, 0, sizeof(j->pages));
    memset(j->code_bits, 0, sizeof(j->code_bits));
    memset(j->heat, 0, sizeof(j->heat));
    for (uint32_t k = 0; j->jr && k < JIT_JR; k++) {
        j->jr[k].va = j->jr[k].pa = 1;                  /* (no target matches: pa's a page) */
    }
    j->st.flushes++;
}

bool mips_jit_init(mips_t *m, void *state, void *arena, uint32_t arena_bytes)
{
    mips_jit_t *j = state;
    memset(j, 0, sizeof(*j));
    j->blocks = (jit_block_t *)(j + 1);
    j->arena = arena;
    j->end = j->arena + arena_bytes;
    j->rt_lo = j->top = j->arena + ((arena_bytes / 2) & ~(uint32_t)127);   /* (the routines in the middle) */
    j->lim = j->end;
#ifndef ESP_PLATFORM
    rvsim_arena(arena, arena_bytes);
#endif
    if (!jit_rv_routines(m, j)) {
        m->jit = NULL;
        return false;
    }
    j->rt_hi = (uint8_t *)(((uintptr_t)j->top + 127) & ~(uintptr_t)127);
    j->code0 = j->arena;
    sync_code(j->rt_lo, (size_t)(j->top - j->rt_lo));
    j->hot = JIT_HOT;
    j->chain = JIT_CHAIN;
    j->chain_far = JIT_CHAIN_FAR;
    j->max_insns = JIT_MAX_INSNS;
    flush_all(j);
    j->st.flushes = 0;
    memset(m->jit_memo, 0xFF, sizeof(m->jit_memo));    /* (the slots empty: JIT_MEMO_NONE) */
    m->jit = j;
    m->jit_on = true;
    return true;
}

/* Code written through the data cache, run through the instruction cache.
 * The P4's L2 cache holds PSRAM's code and data alike, so the L1 D-cache's
 * lines written back into it and the L1 I-caches' dropped are enough
 * (esp_cache_msync() also wrote the L2's lines out to PSRAM and dropped
 * them, so a new block came back from PSRAM: two critical sections a
 * sync, ~7% of the Tab5's core 1 while a program starts). Under the cache
 * operations' lock, which core 0's syncs take too */
static void sync_code(void *p, size_t n)
{
#ifdef ESP_PLATFORM
    uintptr_t lo = (uintptr_t)p & ~(uintptr_t)127, hi = ((uintptr_t)p + n + 127) & ~(uintptr_t)127;
    esp_cache_sync_ops_enter_critical_section();
    cache_ll_l1_writeback_dcache_addr(CACHE_LL_ID_ALL, (uint32_t)lo, (uint32_t)(hi - lo));
    cache_ll_l1_invalidate_icache_addr(CACHE_LL_ID_ALL, (uint32_t)lo, (uint32_t)(hi - lo));
    esp_cache_sync_ops_exit_critical_section();
#else
    (void)p;
    (void)n;
#endif
}

static jit_block_t *lookup(mips_jit_t *j, uint32_t va, uint32_t pa)
{
    for (uint32_t i = j->hash[hash_va(va)]; i;) {
        jit_block_t *b = &j->blocks[i - 1];
        if (b->va == va && b->pa == pa) {
            return b;
        }
        i = b->hnext;
    }
    return NULL;
}

/* The blocks from pa's page dropped */
static void drop_page(mips_jit_t *j, uint32_t pa)
{
    uint32_t page = pa >> 12;
    uint16_t *pp = &j->pages[hash_page(pa)];
    while (*pp) {
        uint16_t me = *pp;
        jit_block_t *b = &j->blocks[me - 1];
        if (b->pa >> 12 != page) {
            pp = &b->pnext;
            continue;
        }
        *pp = b->pnext;
        for (uint16_t *hp = &j->hash[hash_va(b->va)]; *hp; hp = &j->blocks[*hp - 1].hnext) {
            if (*hp == me) {
                *hp = b->hnext;
                break;
            }
        }
        jit_rv_kill(b->entry);                          /* (links into it go back to the dispatcher; a stub's
                                                           load in flight stays so) */
        jit_jr_t *e = &j->jr[(b->va >> 2) & (JIT_JR - 1)];
        if (e->entry == b->entry) {
            e->va = e->pa = 1;                          /* (it would only jump to the dispatcher now) */
        }
        sync_code((void *)(uintptr_t)b->entry, 4);
        j->st.drops++;
    }
    j->code_bits[page >> 3] &= (uint8_t)~(1u << (page & 7));
}

void mips_jit_wrote(mips_t *m, uint32_t pa)
{
    drop_page(m->jit, pa);
}

void mips_jit_invalidate(mips_t *m, uint32_t pa, uint32_t bytes)
{
    mips_jit_t *j = m->jit;
    if (!j || !bytes) {
        return;
    }
    for (uint32_t p = pa & ~0xFFFu; p < pa + bytes && p < 0x20000000u; p += 4096) {
        if (j->code_bits[p >> 15] & (1u << ((p >> 12) & 7))) {
            drop_page(j, p);
        }
        if (p + 4096 < p) {
            break;
        }
    }
}

void mips_jit_flush(mips_t *m)
{
    if (m->jit) {
        m->jit->flush_pending = true;                   /* (a block may be running: between blocks) */
    }
}

#define JIT_BLOCK_ROOM  16384           /* the arena left before a translation (a block is ~4 KB at most) */

/* The arena's bytes holding blocks */
static uint32_t code_used(const mips_jit_t *j)
{
    return (uint32_t)(j->lim == j->end ? (j->rt_lo - j->code0) + (j->top - j->rt_hi) : j->top - j->code0);
}

static jit_block_t *translate(mips_t *m, mips_jit_t *j, uint32_t va, uint32_t pa, bool cached, bool iso)
{
    if (j->lim - j->top < JIT_BLOCK_ROOM && j->lim == j->rt_lo) {
        j->top = j->rt_hi;                              /* (below the routines full: on above them) */
        j->lim = j->end;
    }
    if (j->nblocks >= JIT_BLOCKS || j->lim - j->top < JIT_BLOCK_ROOM) {
        flush_all(j);
    }
    uint8_t *at = j->top;
    uint32_t reads0;
    uint32_t entry = jit_rv_block(m, j, va, pa, cached, iso, &reads0);
    if (!entry) {
        j->st.untranslatable++;
        return NULL;
    }
    sync_code(at, (size_t)(j->top - at));
    uint16_t me = (uint16_t)(j->nblocks + 1);
    jit_block_t *b = &j->blocks[j->nblocks++];
    b->va = va;
    b->pa = pa | iso;                                   /* (a block for the caches isolated: found only then) */
    b->entry = entry;
    b->reads0 = reads0 & ~JIT_NO_WAIT;
    uint32_t h = hash_va(va), hp = hash_page(pa);
    b->hnext = j->hash[h];
    j->hash[h] = me;
    b->pnext = j->pages[hp];
    j->pages[hp] = me;
    j->code_bits[pa >> 15] |= (uint8_t)(1u << ((pa >> 12) & 7));
    j->st.translations++;
    j->st.code_bytes += (uint32_t)(j->top - at);
    return b;
}

/* An exit's slot already made a jump (its first word the addi of s2) */
static inline bool linked(uint32_t slot, uint32_t done)
{
    return *(const uint32_t *)(uintptr_t)slot == (0x13u | (uint32_t)S2_REG << 7 | (uint32_t)S2_REG << 15 | done << 20);
}

static inline bool irq_due(const mips_t *m)
{
    return (m->status & MIPS_SR_IEC) && (((m->cause & 0x300u) | mips_ip_lines(m)) & m->status & MIPS_SR_IM);
}

uint32_t mips_jit_c0_sr(mips_t *m, int n, uint32_t v)
{
    uint32_t sr = m->status;
    mips_cp0_write(m, n, v);
    return ((sr ^ m->status) & (MIPS_SR_KUC | MIPS_SR_ISC | MIPS_SR_SWC)) || irq_due(m);
}

uint32_t mips_jit_c0_op(mips_t *m, uint32_t fn)
{
    mips_jit_cop0(m, fn);
    return fn == 0x10 && irq_due(m);                    /* (RFE: KUc the block takes again itself) */
}

/* The wait-loop skip's check after every MIPS_WAIT_EVERY instructions, as
 * mips_run()'s loop has it (with one-instruction blocks at the same places) */
static inline void wait_tick(mips_t *m, unsigned *tick, uint32_t n)
{
    if (m->wait_skip && m->bus.peek && (*tick += n) >= MIPS_WAIT_EVERY) {
        *tick = mips_wait_check(m) < 0 ? MIPS_WAIT_EVERY - 1 : 0;
    }
}

/* The interpreter from a PC without a block to the next jump's target (or
 * an exception, or the slice's end) */
static void interp_run(mips_t *m, unsigned *tick)
{
    for (int k = 0; k < 256 && m->clk < m->until; k++) {
        bool slot = m->delay;
        mips_step(m);
        m->jit->st.interp_steps++;
        wait_tick(m, tick, 1);
        if (slot || m->exc_taken) {
            break;
        }
    }
}

/* The block at the PC, if there is one */
static jit_block_t *block_at(mips_t *m, mips_jit_t *j)
{
    uint32_t pa;
    bool cached;
    return !(m->pc & 3) && mips_jit_fetch_pa(m, m->pc, &pa, &cached) ? lookup(j, m->pc, pa) : NULL;
}

static inline uint32_t enter(mips_jit_t *j, mips_t *m, uint32_t entry)
{
#ifdef ESP_PLATFORM
    return ((uint32_t (*)(mips_t *, uint32_t))(uintptr_t)j->enter)(m, entry);
#else
    return rvsim_call2(j->enter, (uint32_t)(uintptr_t)m, entry);
#endif
}

void mips_jit_run(mips_t *m)
{
    mips_jit_t *j = m->jit;
    unsigned tick = 0;
    uint32_t pend_slot = 0, pend_target = 0, pend_done = 0;     /* the last exit, if it can be linked */
    uint32_t pend_flushes = 0;                          /* (the flushes then: its slot's code gone since if more) */
    uint32_t pend_jr = 0;                               /* (... or a JR's target the table didn't have) */
    uint32_t pend_how = 0;                              /* (... JIT_XPAGE, JIT_FLIGHT: through a stub) */
    bool pend_iso = false;                              /* (... from a block for the caches isolated) */
    while (m->clk < m->until) {
        uint32_t link_slot = pend_slot, jr_target = pend_jr;
        pend_slot = pend_jr = 0;
        if (j->flush_pending) {
            flush_all(j);
        }
        bool iso = (m->status & (MIPS_SR_ISC | MIPS_SR_SWC)) != 0;
        if (m->delay || irq_due(m) || (iso && (j->exact || j->no_iso))) {
            /* (the caches isolated or swapped: blocks of their own, below,
               but not when the run must be the interpreter's: its fetches
               refill the cache that then holds data, which blocks don't) */
            uint64_t n = m->insns;
            j->st.turns[JIT_T_STEP]++;
            mips_step(m);
            j->st.interp_insns += m->insns - n;
            wait_tick(m, &tick, 1);
            continue;
        }
        uint32_t va = m->pc, pa;
        bool cached;
        jit_block_t *b = NULL;
        if (!(va & 3) && mips_jit_fetch_pa(m, va, &pa, &cached)) {
            b = lookup(j, va, pa | iso);
            if (!b) {
                uint8_t *h = &j->heat[hash_va(va) & (JIT_HEAT - 1)];
                if (*h < j->hot) {
                    (*h)++;
                } else {
                    b = translate(m, j, va, pa, cached, iso);
                    *h = 0;                             /* (translated, or not translatable here: the PCs
                                                           sharing the counter count from 0 again) */
                }
            }
        }
        if (!b) {
            uint64_t n = m->insns;
            j->st.turns[JIT_T_INTERP]++;
            interp_run(m, &tick);
            j->st.interp_insns += m->insns - n;
            continue;
        }
        if (m->ld_reg) {
            if (b->reads0 & (1u << m->ld_reg)) {
                uint64_t n = m->insns;
                j->st.turns[JIT_T_LDREAD]++;
                mips_step(m);                           /* (it reads the load's old value) */
                j->st.interp_insns += m->insns - n;
                wait_tick(m, &tick, 1);
                continue;
            }
            m->r[m->ld_reg] = m->ld_val;
            m->ld_reg = 0;
        }
        if (link_slot && pend_flushes == j->st.flushes && b->va == pend_target && pend_iso == iso &&
            !linked(link_slot, pend_done)) {
            uint32_t to = b->entry;
            if (pend_how) {                             /* (checked at each pass: a stub; the target's first
                                                           instruction doesn't read a load in flight, above) */
                uint8_t *at = j->top;
                to = j->lim - j->top >= JIT_BLOCK_ROOM ? jit_rv_stub(j, b->va, b->pa, b->entry, pend_how) : 0;
                if (to) {
                    sync_code(at, (size_t)(j->top - at));
                    j->st.stubs++;
                }
            }
            if (to) {
                jit_rv_link(link_slot, pend_done, to);  /* (the last exit straight to this block from now on) */
                sync_code((void *)(uintptr_t)link_slot, 12);
                j->st.links++;
            }
        }
        if (jr_target && b->va == jr_target && !iso) {  /* (the JR's target from the table from now on) */
            jit_jr_t *e = &j->jr[(b->va >> 2) & (JIT_JR - 1)];
            e->va = b->va;
            e->pa = b->pa & ~0xFFFu;
            e->entry = b->entry;
            j->st.jr_fills++;
        }
        uint64_t chain = m->clk + (b->reads0 & JIT_NO_WAIT || mips_wait_quiet(m, va) ? j->chain_far : j->chain);
                                                        /* (longer where a check would find no loop to pass:
                                                           the chain's end only a turn; IRIX's idle loop
                                                           still found after JIT_CHAIN) */
        m->chain_end = (uint32_t)(j->exact || m->until < chain ? m->until : chain);
        m->chain_insns = 0;
        const uint32_t *rec = (const uint32_t *)(uintptr_t)enter(j, m, b->entry);
        uint32_t done = (rec[1] & JIT_DONE) + m->chain_insns;
        bool looped = false;
        if (rec[1] & JIT_LINKABLE) {
            pend_slot = rec[1] & JIT_SLOT_WORD ? rec[2] : (uint32_t)(uintptr_t)rec - 16;
            pend_flushes = j->st.flushes;
            pend_target = rec[0];
            pend_done = rec[1] & JIT_DONE;
            pend_how = rec[1] & (JIT_XPAGE | JIT_FLIGHT);
            pend_iso = iso;
            looped = linked(pend_slot, pend_done);      /* (out because the chain's time ran out) */
            j->st.turns[looped ? JIT_T_TIME : JIT_T_UNLINKED]++;
        } else if (rec[1] & JIT_JRT) {
            pend_jr = m->pc;                            /* (set by the routine; aligned, or no block has it) */
            j->st.jr_misses++;
            j->st.turns[(int32_t)((uint32_t)m->clk - m->chain_end) >= 0 ? JIT_T_JR_TIME : JIT_T_JR_MISS]++;
                                                        /* (as s_rjr: the clock's low word against chain_end) */
        } else {
            j->st.turns[JIT_T_WHY + JIT_WHY_OF(rec[1])]++;
        }
        if (rec[1] & JIT_DELAY) {
            m->pc = rec[0];                             /* (exact mode: stopped before a delay slot) */
            m->delay = true;
        } else {
            if (rec[0] != JIT_PC_SET) {
                m->pc = rec[0];
            }
            m->npc = m->pc + 4;
            m->delay = false;
        }
        m->insns += done;
        j->st.blocks_run++;
        j->st.block_insns += done;
        if (j->exact) {
            wait_tick(m, &tick, done);
        } else if (looped && m->wait_skip && m->bus.peek) {
            /* a chain ran out of time without leaving translated code: a loop,
               likely a wait (IRIX's idle loop is two linked blocks), so the
               check at once, not after the rest of MIPS_WAIT_EVERY; but not
               where it found no loop before (a long chain runs out of time in
               straight code too: the same blocks scanned again and again) */
            jit_block_t *t = block_at(m, j);
            if (!t || !(t->reads0 & JIT_NO_WAIT)) {
                uint64_t none = m->wait.no[MIPS_WAIT_NO_FIND];
                m->wait.near = m->pc;
                tick = MIPS_WAIT_EVERY;
                wait_tick(m, &tick, done);
                if (t && m->wait.no[MIPS_WAIT_NO_FIND] != none) {
                    t->reads0 |= JIT_NO_WAIT;
                }
            }
        }
        /* (else no check: a loop the check can pass has only branches and J,
           all linked once translated, so it runs as such a chain; the checks
           after other chains, and the scans repeated at the same blocks, were
           ~7% of the Tab5's core 1 at a play's start, 2026-12-10) */
    }
}

void mips_jit_groups(const mips_t *m, char *buf, int len)
{
    const mips_jit_t *j = m->jit;
    snprintf(buf, (size_t)len, "%u loads and stores translated in groups by base register, %u of them a group's first",
             j ? (unsigned)j->st.memo_sites : 0, j ? (unsigned)j->st.memo_firsts : 0);
}

void mips_jit_why(const mips_t *m, char *buf, int len)
{
    static const char *const name[JIT_T_N] = {
        "step", "interp", "ldread", "time", "unlinked", "jr-time", "jr-miss",
        "dropped", "page-j", "page-b", "page-f", "flight", "cop0-slot", "cop0", "jr-flight", "jr-cop0", "jr-off",
        "exc", "exact", "xmiss",
    };
    const mips_jit_t *j = m->jit;
    int n = snprintf(buf, (size_t)len, "%u links through stubs; turns:", j ? (unsigned)j->st.stubs : 0u);
    for (int k = 0; j && k < JIT_T_N && n < len; k++) {
        if (j->st.turns[k]) {
            n += snprintf(buf + n, (size_t)(len - n), " %s %u", name[k] ? name[k] : "?", (unsigned)j->st.turns[k]);
        }
    }
}

uint32_t mips_jit_stop(mips_t *m)
{
    return m->clk >= m->until || irq_due(m);
}

void mips_jit_report(const mips_t *m, char *buf, int len)
{
    const mips_jit_t *j = m->jit;
    if (!j) {
        snprintf(buf, (size_t)len, "no translator");
        return;
    }
    uint64_t all = j->st.block_insns + j->st.interp_insns;
    snprintf(buf, (size_t)len,
             "%s; %u translations (%u blocks now, %u KB of code of %u), %u flushes, %u drops, %u untranslatable, %u links, "
             "%u JR/JALR to the dispatcher (%u entries filled); "
             "%llu chains run (%.1f instructions each), %.1f%% of instructions in blocks",
             m->jit_on ? "on" : "off", (unsigned)j->st.translations, (unsigned)j->nblocks,
             (unsigned)(code_used(j) >> 10),
             (unsigned)(((j->rt_lo - j->code0) + (j->end - j->rt_hi)) >> 10), (unsigned)j->st.flushes,
             (unsigned)j->st.drops, (unsigned)j->st.untranslatable, (unsigned)j->st.links,
             (unsigned)j->st.jr_misses, (unsigned)j->st.jr_fills,
             (unsigned long long)j->st.blocks_run,
             j->st.blocks_run ? (double)j->st.block_insns / (double)j->st.blocks_run : 0.0,
             all ? 100.0 * (double)j->st.block_insns / (double)all : 0.0);
}
#endif
