/*
 * The MIPS core with a flat memory for tests driven from Python (ctypes).
 * Physical memory: 4 MB of RAM from 0 and a 256 KB "PROM" at 0x1FC00000
 * (writable here), big-endian; any other address is a bus error on fetches
 * and reads, and a write there is counted (the R3000 can't take a bus error
 * on a store). The bus accesses are counted, so tests can see what the
 * caches kept off the bus; wait states can be added to every access.
 */
#include <stdlib.h>
#include <string.h>
#include "mips.h"

#define RAM_SIZE    (4u << 20)
#define ROM_BASE    0x1FC00000u
#define ROM_SIZE    (256u << 10)

typedef struct {
    mips_t cpu;
    _Alignas(4) uint8_t ram[RAM_SIZE];  /* host-order words, as mips.h's bus `ram` wants: the byte at pa is
                                           ram[pa ^ 3] (shim_mem_read/write() for the tests) */
    uint8_t rom[ROM_SIZE];              /* big-endian bytes */
    uint64_t fetches, reads, writes, bad_writes;
    uint32_t last_write_pa, last_write_value;
    int last_write_size;
    uint32_t wait;                      /* clocks added to every bus access */
    uint32_t *cache_mem;
    uint8_t *units[1];                  /* the RAM as the bus's `ram` (the wait-loop skip reads code there) */
} shim_t;

/* The byte at pa (RAM: its host-order word's, pa ^ 3), if size bytes from
   pa are there */
static uint8_t *where(shim_t *t, uint32_t pa, int size)
{
    if (pa < RAM_SIZE && pa + (uint32_t)size <= RAM_SIZE) {
        return &t->ram[pa ^ 3];
    }
    if (pa >= ROM_BASE && pa - ROM_BASE < ROM_SIZE && pa - ROM_BASE + (uint32_t)size <= ROM_SIZE) {
        return &t->rom[pa - ROM_BASE];
    }
    return NULL;
}

static int bus_read(void *ctx, uint32_t pa, int size, uint32_t *v)
{
    shim_t *t = ctx;
    t->reads++;
    t->cpu.clk += t->wait;
    if (!where(t, pa, size)) {
        return 1;
    }
    uint32_t x = 0;
    for (int i = 0; i < size; i++) {
        x = x << 8 | *where(t, pa + (uint32_t)i, 1);
    }
    *v = x;
    return 0;
}

static void bus_write(void *ctx, uint32_t pa, int size, uint32_t v)
{
    shim_t *t = ctx;
    t->writes++;
    t->cpu.clk += t->wait;
    t->last_write_pa = pa;
    t->last_write_value = v;
    t->last_write_size = size;
    if (!where(t, pa, size)) {
        t->bad_writes++;
        return;
    }
    for (int i = size - 1; i >= 0; i--) {
        *where(t, pa + (uint32_t)i, 1) = (uint8_t)v;
        v >>= 8;
    }
}

static int bus_fetch(void *ctx, uint32_t pa, uint32_t *insn)
{
    shim_t *t = ctx;
    t->fetches++;
    t->reads--;                         /* (counted as a fetch, not a read) */
    return bus_read(ctx, pa, 4, insn);
}

/* Plain memory without side effects (the wait-loop skip's bus.peek) */
static int bus_peek(void *ctx, uint32_t pa, uint32_t *word)
{
    shim_t *t = ctx;
    pa &= ~3u;
    if (!where(t, pa, 4)) {
        return 1;
    }
    uint32_t x = 0;
    for (int i = 0; i < 4; i++) {
        x = x << 8 | *where(t, pa + (uint32_t)i, 1);
    }
    *word = x;
    return 0;
}

shim_t *shim_new(int icache_kb, int dcache_kb, int iblock, int dblock, int fpu)
{
    shim_t *t = calloc(1, sizeof(*t));
    mips_model_t m = {
        .prid = 0x0230, .icache_kb = icache_kb, .dcache_kb = dcache_kb,
        .iblock = iblock, .dblock = dblock,
        .fpu = fpu != 0, .fcr0 = 0x0340, .fpu_irq = 0,
    };
    t->units[0] = t->ram;
    mips_bus_t b = { .ctx = t, .fetch = bus_fetch, .read = bus_read, .write = bus_write,
                     .ram = t->units, .ram_units = 1, .ram_shift = 22 };
    uint32_t bytes = mips_cache_bytes(&m);
    t->cache_mem = bytes ? malloc(bytes) : NULL;
    mips_init(&t->cpu, &m, &b, t->cache_mem);
    return t;
}

void shim_free(shim_t *t)
{
    free(t->cache_mem);
    free(t);
}

void shim_set_reg(shim_t *t, int r, uint32_t v) { mips_set_reg(&t->cpu, r, v); }
uint32_t shim_get_reg(shim_t *t, int r) { return mips_reg(&t->cpu, r); }
void shim_set_hilo(shim_t *t, uint32_t hi, uint32_t lo) { t->cpu.hi = hi; t->cpu.lo = lo; }
uint32_t shim_get_hi(shim_t *t) { return t->cpu.hi; }
uint32_t shim_get_lo(shim_t *t) { return t->cpu.lo; }
void shim_set_pc(shim_t *t, uint32_t pc) { t->cpu.pc = pc; t->cpu.npc = pc + 4; t->cpu.delay = false; }
uint32_t shim_get_pc(shim_t *t) { return t->cpu.pc; }
uint32_t shim_get_npc(shim_t *t) { return t->cpu.npc; }
int shim_get_delay(shim_t *t) { return t->cpu.delay; }
uint32_t shim_cp0(shim_t *t, int n) { return mips_cp0_read(&t->cpu, n); }
void shim_set_cp0(shim_t *t, int n, uint32_t v) { mips_cp0_write(&t->cpu, n, v); }
/* Status as a whole, read-only bits included (to set up a test) */
void shim_set_status_raw(shim_t *t, uint32_t v) { t->cpu.status = v; mips_cp0_write(&t->cpu, 12, v); t->cpu.status = v; }
void shim_set_tlb(shim_t *t, int e, uint32_t hi, uint32_t lo) { t->cpu.tlb[e].hi = hi; t->cpu.tlb[e].lo = lo; mips_tlb_changed(&t->cpu); }
uint32_t shim_tlb_hi(shim_t *t, int e) { return t->cpu.tlb[e].hi; }
uint32_t shim_tlb_lo(shim_t *t, int e) { return t->cpu.tlb[e].lo; }
void shim_set_irq(shim_t *t, int lines) { mips_set_irq(&t->cpu, (uint8_t)lines); }
void shim_set_cpcond(shim_t *t, int n, int level) { mips_set_cpcond(&t->cpu, n, level != 0); }
uint64_t shim_clk(shim_t *t) { return t->cpu.clk; }
void shim_set_clk(shim_t *t, uint64_t c) { t->cpu.clk = c; }
void shim_set_wait(shim_t *t, uint32_t w) { t->wait = w; }
uint64_t shim_insns(shim_t *t) { return t->cpu.insns; }
uint64_t shim_fetches(shim_t *t) { return t->fetches; }
uint64_t shim_reads(shim_t *t) { return t->reads; }
uint64_t shim_writes(shim_t *t) { return t->writes; }
uint64_t shim_bad_writes(shim_t *t) { return t->bad_writes; }
uint32_t shim_last_write_pa(shim_t *t) { return t->last_write_pa; }
uint32_t shim_last_write_value(shim_t *t) { return t->last_write_value; }
int shim_last_write_size(shim_t *t) { return t->last_write_size; }
uint8_t *shim_ram(shim_t *t) { return t->ram; }
/* The RAM's bytes in the MIPS's order (the RAM itself is host-order words) */
void shim_mem_write(shim_t *t, uint32_t pa, const uint8_t *buf, uint32_t n)
{
    for (uint32_t i = 0; i < n && pa + i < RAM_SIZE; i++) t->ram[(pa + i) ^ 3] = buf[i];
}
void shim_mem_read(shim_t *t, uint32_t pa, uint8_t *buf, uint32_t n)
{
    for (uint32_t i = 0; i < n && pa + i < RAM_SIZE; i++) buf[i] = t->ram[(pa + i) ^ 3];
}
uint8_t *shim_rom(shim_t *t) { return t->rom; }
void shim_reset(shim_t *t) { mips_reset(&t->cpu); }
uint32_t shim_fpr(shim_t *t, int r) { return t->cpu.fpr[r & 31]; }
void shim_set_fpr(shim_t *t, int r, uint32_t v) { t->cpu.fpr[r & 31] = v; }
uint32_t shim_fcr31(shim_t *t) { return t->cpu.fcr31; }
void shim_set_fcr31(shim_t *t, uint32_t v) { t->cpu.fcr31 = v; }
int shim_fpu_line(shim_t *t) { return t->cpu.fpu_line; }
/* The load in flight (its register, 0 none) and its value */
int shim_ld_reg(shim_t *t) { return t->cpu.ld_reg; }
uint32_t shim_ld_val(shim_t *t) { return t->cpu.ld_val; }
/* A cache entry: d 1 the D-cache, 0 the I-cache (not swapped) */
uint32_t shim_cache_tag(shim_t *t, int d, uint32_t i) { mips_cache_t *c = d ? &t->cpu.dc : &t->cpu.ic; return c->w ? c->w[i & c->mask].tag : 0; }
uint32_t shim_cache_data(shim_t *t, int d, uint32_t i) { mips_cache_t *c = d ? &t->cpu.dc : &t->cpu.ic; return c->w ? c->w[i & c->mask].data : 0; }

/* One instruction; the exception it took (its ExcCode), else -1 */
int shim_step(shim_t *t)
{
    uint64_t before = t->cpu.exceptions;
    mips_step(&t->cpu);
    return t->cpu.exceptions != before ? t->cpu.last_exc : -1;
}

/* The wait-loop skip on (the bus's peek given) or off; the skips so far */
void shim_set_wait_skip(shim_t *t, int on)
{
    t->cpu.bus.peek = on ? bus_peek : NULL;
    t->cpu.wait_skip = on != 0;
}

uint64_t shim_wait_skips(shim_t *t) { return t->cpu.wait.skips; }

uint64_t shim_run(shim_t *t, uint64_t clocks)
{
    return mips_run(&t->cpu, t->cpu.clk + clocks);
}

const char *shim_disasm(uint32_t insn, uint32_t pc)
{
    static char buf[96];
    return mips_disasm(insn, pc, buf, sizeof(buf));
}
