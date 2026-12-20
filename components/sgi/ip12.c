/*
 * The IRIS Indigo R3000's board (ip12.h): the CPU's bus, the PIC, INT2 and
 * the 8254, HPC1.5 and its PBUS devices, time and interrupts, resets. From
 * docs/hardware.md's IP12 part; what no source says is decided here, each
 * decision marked "(ours)".
 *
 * Registers narrower than an access: a byte register answers at every byte
 * address its device decodes (a wider read gives it in every lane, a write
 * takes the value's low byte); a word register gives an access the lanes it
 * covers (esp32sun's rule, as no IP12 source says otherwise).
 *
 * Wait states (ours: no IP12 bus timing is documented): a word from memory
 * through the bus (an uncached read or a cache refill's word) 2 clocks, the
 * PROM 12 (a 16-bit EPROM on the PBUS: two cycles a word), the PIC 4, the
 * HPC1.5 and its PBUS devices 8; writes go through the R3000's write buffer
 * and cost nothing.
 */
#include <stdio.h>
#include <string.h>
#include "ip12.h"

#define WAIT_RAM        2
#define WAIT_PROM       12
#define WAIT_PIC        4
#define WAIT_HPC        8
#define WAIT_GFX        8               /* LG1 over GIO (ours) */

/* The PIC's mode register (read only): the R3000A's reset modes, its bits
 * active low as the PROM reads them (refill words = 4 << (~MODE & 3) for
 * data, bits 3:2 for instructions; bit 4 instruction streaming, bit 6
 * partial stores). An Indigo's values aren't documented (ours): 16-word
 * instruction and 4-word data refills, streaming and partial stores on; the
 * CPU model's refill blocks follow.
 */
#define PIC_MODE        0x57u
#define IBLOCK          16
#define DBLOCK          4

/* SYSID: revision C (bits 8:6, ours: not documented for the Indigo); bit 0
 * clear: an FPU is fitted. The PROM's hinv prints "with FPU" only while bit
 * 0 is 0 (MAME's reading; NetBSD names the bit "FPU exists")
 */
#define PIC_SYSID       (2u << 6)
#define SYSID_GDMA_ERR  0x04u           /* graphics DMA error, done (NetBSD's picreg.h) */
#define SYSID_GDMA_DONE 0x08u

/* The board revision register: bit 15 an Indigo, 14:12 revision 0 (HP1:
 * NetBSD machdep.c; MAME's value too)
 */
#define BOARD_REV       0x00008000u

/* The 93CS56's self-timed write: 5 ms, the data sheet's typical */
#define EEPROM_WRITE_US 5000

/* The WD33C93A's CLK: 20 MHz (NetBSD, all HPCs; MAME says 10: docs/hardware.md) */
#define SCSI_HZ         20000000u

/* The clock's year counter: IRIX 5.3 reads it as years since 1970 (with
 * 1940, NetBSD's clockvar.h base, its miniroot showed 2026's counter 86 as
 * 2056, wrapped to 1920: 2026-12-05); NetBSD would read 2026's 56 as 1996
 */
#define RTC_YEAR_BASE   1970

/* Absent devices, their first access logged */
enum {
    DEV_LOCAL, DEV_VME, DEV_GFX, DEV_GIO, DEV_GIO_HPC, DEV_PIC, DEV_HPC, DEV_SEEQ, DEV_SCSI, DEV_DSP,
    DEV_SCC2, DEV_MDAC, DEV_PBUS, DEV_INT2, DEV_SRAM, DEV_PROM_HIGH, DEV_HIGH, DEV_DMA, DEV_WATCHDOG,
    DEV_SCSI_DMA_NOWHERE, DEV_SCSI_DMA_DIR, DEV_LPT, DEV_GDMA, DEV_DSP_IO, DEV_DSP_HANDRX,
};

static const char *const s_dev_names[] = {
    "local memory no bank covers", "VME space",
    "graphics with no board there (GR2 at 0x1F000000, LG1's heads at 0x1F3F0000, 0x1F3F8000): reads all ones, writes go nowhere",
    "the GIO expansion slots", "a GIO card's HPC (0x1F900000-0x1FB7FFFF)", "a PIC address with no register",
    "an HPC1.5 address with no register", "(unused)", "the WD33C93A SCSI chip",
    "the DSP56001 (its interface's registers and its SRAM are kept; it doesn't run)",
    "the third SCC (the 4D/3x's: absent on an Indigo, its PBUS cycles go nowhere)", "the headphone gain MDACs",
    "a PBUS address with nothing known there", "an INT2 address with no register", "the DSP's SRAM",
    "the boot PROM's space past 256 KB", "physical space above 0x20000000",
    "HPC1.5's parallel port DMA (its registers are kept, no data moves)",
    "the PIC's watchdog (its period isn't known)",
    "HPC1.5's SCSI DMA to or from an address with no memory (writes dropped, reads all ones)",
    "HPC1.5's SCSI DMA running the other way than the WD33C93A's data phase (it waits)",
    "the parallel port's external registers (0x1FB80130-13F, NetBSD's HPC1_LPT_DEVREGS at 0x132: latches, no "
    "printer)",
    "the PIC's graphics DMA to a GIO address with no LG1 there (nothing moves)",
    "the DSP's I/O space where nothing is known (Y:$FFC0-$FFDF, $FFEE-$FFEF, $FFFE-$FFFF; the SCCs at "
    "$FFF0-$FFFB: not reached from the DSP)",
    "HANDRX from the CPU (no program seen uses it: kept, the DSP not told)",
};

static void logf_(ip12_t *m, const char *fmt, unsigned a, unsigned b)
{
    if (m->cfg.log) {
        char text[200];
        snprintf(text, sizeof(text), fmt, a, b);
        m->cfg.log(m->cfg.ctx, text);
    }
}

static void note(ip12_t *m, int dev, uint32_t pa, bool write)
{
    if (!(m->logged & (1u << dev))) {
        m->logged |= 1u << dev;
        if (m->cfg.log) {
            char text[240];
            snprintf(text, sizeof(text), "%s: not emulated (%s %08X, PC %08X)", s_dev_names[dev],
                     write ? "write" : "read", (unsigned)pa, (unsigned)m->cpu.pc);
            m->cfg.log(m->cfg.ctx, text);
        }
    }
}

static inline uint32_t mask_of(int size)
{
    return size >= 4 ? 0xFFFFFFFFu : (1u << (8 * size)) - 1;
}

static inline uint32_t lanes_get(uint32_t word, uint32_t a, int size)
{
    int sh = 8 * (4 - (int)(a & 3) - size);
    return (word >> (sh > 0 ? sh : 0)) & mask_of(size);
}

static inline uint32_t lanes_put(uint32_t word, uint32_t a, int size, uint32_t v)
{
    int sh = 8 * (4 - (int)(a & 3) - size);
    sh = sh > 0 ? sh : 0;
    return (word & ~(mask_of(size) << sh)) | (v & mask_of(size)) << sh;
}

static inline uint32_t byte_lanes(uint8_t b, int size)
{
    return b * (0x01010101u & mask_of(size));
}

static inline uint32_t be_get(const uint8_t *p, int size)
{
    switch (size) {
    case 1: return p[0];
    case 2: return (uint32_t)p[0] << 8 | p[1];
    case 3: return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    default: return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
}

static inline void be_put(uint8_t *p, int size, uint32_t v)
{
    switch (size) {
    case 1: p[0] = (uint8_t)v; break;
    case 2: p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; break;
    case 3: p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v; break;
    default: p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; break;
    }
}

/* The RAM's bytes (ip12.h's bank_ram, the CPU's bus `ram`): host-order
 * words, the word at an aligned address its value, so the byte at pa is
 * the host's byte pa ^ 3 and the halfword the host's halfword pa ^ 2 (a
 * little-endian host: the P4, the PCs). Since 2026-12-16 (big-endian
 * bytes before: the translator's loads and stores swapped every word's
 * bytes, ~12% of its RISC-V instructions). u: the unit's bytes, off: pa's
 * offset there */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the RAM's host-order words want a little-endian host"
#endif
static inline uint32_t ram_get(const uint8_t *u, uint32_t off, int size)
{
    if (size == 4 && !(off & 3)) {
        uint32_t w;
        memcpy(&w, u + off, 4);
        return w;
    }
    if (size == 2 && !(off & 1)) {
        uint16_t h;
        memcpy(&h, u + (off ^ 2), 2);
        return h;
    }
    uint32_t v = 0;
    for (int k = 0; k < size; k++) {
        v = v << 8 | u[(off + (uint32_t)k) ^ 3];
    }
    return v;
}

static inline void ram_put(uint8_t *u, uint32_t off, int size, uint32_t v)
{
    if (size == 4 && !(off & 3)) {
        memcpy(u + off, &v, 4);
        return;
    }
    if (size == 2 && !(off & 1)) {
        uint16_t h = (uint16_t)v;
        memcpy(u + (off ^ 2), &h, 2);
        return;
    }
    for (int k = size - 1; k >= 0; k--) {
        u[(off + (uint32_t)k) ^ 3] = (uint8_t)v;
        v >>= 8;
    }
}

/* n bytes between a byte stream (a DMA channel's, in the MIPS's address
 * order) and the RAM at off */
static void ram_copy_in(uint8_t *u, uint32_t off, const uint8_t *buf, uint32_t n)
{
    for (; n && (off & 3); n--, off++) {
        u[off ^ 3] = *buf++;
    }
    for (; n >= 4; n -= 4, off += 4, buf += 4) {
        uint32_t w = (uint32_t)buf[0] << 24 | (uint32_t)buf[1] << 16 | (uint32_t)buf[2] << 8 | buf[3];
        memcpy(u + off, &w, 4);
    }
    for (; n; n--, off++) {
        u[off ^ 3] = *buf++;
    }
}

static void ram_copy_out(uint8_t *buf, const uint8_t *u, uint32_t off, uint32_t n)
{
    for (; n && (off & 3); n--, off++) {
        *buf++ = u[off ^ 3];
    }
    for (; n >= 4; n -= 4, off += 4, buf += 4) {
        uint32_t w;
        memcpy(&w, u + off, 4);
        buf[0] = (uint8_t)(w >> 24);
        buf[1] = (uint8_t)(w >> 16);
        buf[2] = (uint8_t)(w >> 8);
        buf[3] = (uint8_t)w;
    }
    for (; n; n--, off++) {
        *buf++ = u[off ^ 3];
    }
}

/* ---- Interrupts: Int0 the FPU's (the CPU's own), Int1 INT2's local 0,
 * Int2 local 1, Int3 the 8254's timer 0, Int4 timer 1, Int5 the PIC's bus
 * error (docs/hardware.md) ---- */

static void update_irq(ip12_t *m)
{
    uint8_t map = 0;                                    /* (VME's requests: none on an Indigo) */
    uint8_t l0 = (uint8_t)(m->local0 | ((map & m->map_mask0) ? 0x80 : 0));
    uint8_t l1 = (uint8_t)(m->local1 | ((map & m->map_mask1) ? 0x08 : 0) | (m->vr_pending ? 0x80 : 0));
    uint8_t lines = (uint8_t)(((l0 & m->local0_mask) ? 0x02 : 0) | ((l1 & m->local1_mask) ? 0x04 : 0) |
                              (m->timer[0] ? 0x08 : 0) | (m->timer[1] ? 0x10 : 0) | (m->bus_error ? 0x20 : 0));
#ifdef MIPS_III
    if (m->cpu.model.mips3) {
        /* On IP20 the R4000 FPU is on-chip, so INT2's lines sit on Int0..Int4
         * (IP2..IP6) instead of IP12's Int1..Int5. */
        lines >>= 1;
    }
#endif
    mips_set_irq(&m->cpu, lines);
}

/* ---- Time and events: the SCCs' characters, the timers' edges ---- */

static inline uint64_t now_us(const ip12_t *m)
{
    return m->cpu.clk / m->clk_us;
}

static void scc_after(ip12_t *m);
static void dsp_sync(ip12_t *m);
static void dsp_post(ip12_t *m);

static void plan_events(ip12_t *m)
{
    uint64_t t = wd33c93_next_event(&m->scsi);
    uint64_t k = sgikbd_next_event(&m->kbd);            /* (auto-repeat) */
    if (k != UINT64_MAX && k * m->clk_us < t) {
        t = k * m->clk_us;
    }
    if (m->cfg.gfx && m->next_vblank < t) {
        t = m->next_vblank;
    }
    for (int i = 0; i < 2; i++) {
        uint64_t s = escc_next_event(&m->scc[i]);
        t = s < t ? s : t;
        if (!m->timer[i]) {                             /* (a latched timer: its edges change nothing) */
            uint64_t r = pit8254_next_rise(&m->pit, i, m->cpu.clk);
            t = r < t ? r : t;
        }
    }
    if (m->cfg.dsp && !m->cfg.dsp->in_reset && m->hd.next_sync < t) {
        t = m->hd.next_sync;                            /* (the DSP run up to the CPU now and then) */
    }
    m->next_event = t;
}

/* The timers' OUT rose since we last looked: their latches set */
static bool timers(ip12_t *m)
{
    bool changed = false;
    for (int i = 0; i < 2; i++) {
        uint64_t r = pit8254_rises(&m->pit, i, m->cpu.clk);
        if (r != m->timer_seen[i]) {
            m->timer_seen[i] = r;
            if (!m->timer[i]) {
                m->timer[i] = true;
                changed = true;
            }
        }
    }
    return changed;
}

static void events(ip12_t *m)
{
    if (wd33c93_next_event(&m->scsi) <= m->cpu.clk) {
        wd33c93_sync(&m->scsi, m->cpu.clk);
    }
    for (int i = 0; i < 2; i++) {
        if (escc_next_event(&m->scc[i]) <= m->cpu.clk) {
            escc_sync(&m->scc[i], m->cpu.clk);
        }
    }
    if (m->kbd.repeat_key >= 0) {                       /* (a key repeating: the time only then, its
                                                           division a libgcc call on the board) */
        sgikbd_sync(&m->kbd, now_us(m));
    }
    scc_after(m);
    if (m->cfg.gfx && m->cpu.clk >= m->next_vblank) {  /* LG1's vertical retrace, 60 a second (ours: the
                                                           VC1's timing isn't read) */
        lg1_vblank(m->cfg.gfx);
        m->next_vblank += m->info->cpu_hz / 60;
        if (m->int2_config & 0x08) {                    /* (the latch runs while config bit 3 is set) */
            m->vr_pending = true;
            update_irq(m);
        }
    }
    if (timers(m)) {
        update_irq(m);
    }
    if (m->cfg.dsp && m->cpu.clk >= m->hd.next_sync) {
        if (m->cfg.dsp_wake) {
            dsp_post(m);                                /* (the other core runs it meanwhile) */
        } else {
            dsp_sync(m);
        }
    }
    plan_events(m);
}

/* A device's next event may be sooner: the CPU's slice ends there */
static void soon(ip12_t *m)
{
    plan_events(m);
    mips_lower_until(&m->cpu, m->next_event);
}

/* ---- I/O tracing ---- */

static void io_trace(ip12_t *m, bool write, uint32_t pa, int size, uint32_t v)
{
    if (m->io_trace_hi && pa >= m->io_trace_lo && pa <= m->io_trace_hi && m->cfg.log) {
        char text[96];
        snprintf(text, sizeof(text), "io %c %08X/%d %0*X (PC %08X)", write ? 'W' : 'R', (unsigned)pa, size,
                 size * 2, (unsigned)v, (unsigned)m->cpu.pc);
        m->cfg.log(m->cfg.ctx, text);
    }
}

/* A write nothing answers: the PIC's bus error interrupt (the R3000 can't
 * take a bus error on a store: its write buffer)
 */
static void write_error(ip12_t *m, int dev, uint32_t pa)
{
    note(m, dev, pa, true);
    if (!m->bus_error) {
        m->bus_error = true;
        m->bus_error_addr = pa;
        update_irq(m);
    }
}

/* ---- Memory: the PIC's banks ---- */

/* Each bank's configuration half: 5:0 its base in 4 MB units (0x3F: none),
 * 11:8 its size, (n + 1) x 4 MB. A bank holds what its SIMMs hold; a window
 * larger than that shows them again (the SIMMs ignore the address lines they
 * don't have: what the PROM's sizing finds), a window with no SIMMs reads
 * the bus's last word (ours: the PROM writes zeros before it reads an empty
 * bank, as if the bus held it). Lower banks win where windows overlap (ours)
 */
static void map_memory(ip12_t *m)
{
    mips_jit_flush(&m->cpu);                            /* (code from physical addresses that now hold other RAM) */
    memset(m->unit, 0, sizeof(m->unit));
    memset(m->unit_kind, IP12_UNIT_NONE, sizeof(m->unit_kind));
    for (int b = IP12_BANKS - 1; b >= 0; b--) {
        uint32_t cfg = (b & 1) ? m->memcfg[b >> 1] & 0xFFFF : m->memcfg[b >> 1] >> 16;
        uint32_t base = cfg & 0x3F, units = ((cfg >> 8) & 15) + 1;
        if (m->cpu.model.mips3) {
            if (!(cfg & 0x2000)) continue;
            base = cfg & 0xFF;
            units = ((cfg >> 8) & 31) + 1;
        } else if (base == 0x3F) {
            continue;
        }
        for (uint32_t i = 0; i < units && base + i < 64; i++) {
            uint32_t u = base + i;
            if (m->cfg.bank_mb[b] && m->cfg.bank_ram[b]) {
                uint32_t size = (uint32_t)m->cfg.bank_mb[b] << 20;
                uint32_t offset = i << 22;
                if (m->cpu.model.mips3) {
                    /* On the MC a two-rank bank selects its second rank
                     * with the top bit of the programmed window. */
                    bool second = (cfg & 0x4000) && i >= units / 2;
                    bool dual = size == (8u << 20) || size == (32u << 20);
                    if (second && !dual) {
                        m->unit[u] = NULL;
                        m->unit_kind[u] = IP12_UNIT_EMPTY;
                        continue;
                    }
                    if (dual) {
                        size /= 2;
                        offset = (offset & (size - 1)) + (second ? size : 0);
                        size *= 2;
                    }
                }
                m->unit[u] = m->cfg.bank_ram[b] + (offset & (size - 1));
                m->unit_kind[u] = IP12_UNIT_RAM;
            } else {
                m->unit[u] = NULL;
                m->unit_kind[u] = IP12_UNIT_EMPTY;
            }
        }
    }
}

/* ---- The PIC (0x1FA00000) ---- */

static uint32_t *pic_reg(ip12_t *m, uint32_t off, bool write)
{
    switch (off & ~3u) {
    case 0x00000: return &m->cpuctrl;
    case 0x10000: return &m->memcfg[0];
    case 0x10004: return &m->memcfg[1];
    case 0x10100: return &m->refresh;
    case 0x10200: return &m->parity;
    case 0x10204: return &m->cpu_paraddr;
    case 0x10208: return &m->dma_paraddr;
    case 0x20000: return &m->gio_slot[0];
    case 0x20004: return &m->gio_slot[1];
    case 0x20008: return &m->gio_burst;
    case 0x2000C: return &m->gio_delay;
    case 0x80000: case 0x80004: case 0x80008: case 0x8000C:
        return &m->tw[(off >> 2) & 3];
    case 0xA0000: case 0xA0004: case 0xA0008: case 0xA000C: case 0xA0010: case 0xA0014:
        return &m->gdma[((off & 0x1F) >> 2)];
    default:
        (void)write;
        return NULL;
    }
}

static int pic_read(ip12_t *m, uint32_t pa, int size, uint32_t *v)
{
    uint32_t off = pa & 0xFFFFF, w;
    m->cpu.clk += WAIT_PIC;
    switch (off & ~3u) {
    case 0x00004: w = PIC_MODE; break;
    case 0x00008: w = m->sysid; break;
    case 0x10100: case 0x10210: case 0x70000: case 0xA0100:
        w = 0;                                          /* (write-only registers: ours, 0) */
        break;
    default: {
        uint32_t *r = pic_reg(m, off, false);
        if (!r) {
            note(m, DEV_PIC, pa, false);
            return 1;
        }
        w = *r;
        break;
    }
    }
    *v = lanes_get(w, pa, size);
    return 0;
}

static void gdma_run(ip12_t *m);

static void pic_write(ip12_t *m, uint32_t pa, int size, uint32_t v)
{
    uint32_t off = pa & 0xFFFFF;
    switch (off & ~3u) {
    case 0x00004: case 0x00008:
        return;                                         /* (read only) */
    case 0x10210:                                       /* clear the parity errors (and the bus error: ours) */
        m->parity = 0;
        m->bus_error = false;
        update_irq(m);
        return;
    case 0x70000:
        return;                                         /* (the three-way trigger: no GR2) */
    case 0xA0100:
        gdma_run(m);                                    /* (the graphics DMA's start) */
        return;
    default:
        break;
    }
    uint32_t *r = pic_reg(m, off, true);
    if (!r) {
        write_error(m, DEV_PIC, pa);
        return;
    }
    uint32_t before = *r;
    *r = size == 4 ? v : lanes_put(*r, pa, size, v);
    if (r == &m->memcfg[0] || r == &m->memcfg[1]) {
        map_memory(m);
    } else if (r == &m->parity) {
        m->parity = 0;                                  /* NetBSD's bus reset writes it: errors cleared (ours) */
        m->bus_error = false;
        update_irq(m);
    } else if (r == &m->cpuctrl) {
        if ((m->cpuctrl & 0x0200) && !(before & 0x0200)) {
            m->reset_pending = true;                    /* VME SYSRESET: the CPU and the board reset */
            mips_end_run(&m->cpu);
        }
        if ((m->cpuctrl & 0x4000) && !(before & 0x4000)) {
            note(m, DEV_WATCHDOG, pa, true);
        }
    }
}

/* ---- INT2 (0x1FB801C0): byte registers by A5:2 ---- */

static uint8_t int2_read(ip12_t *m, int reg, uint32_t pa, bool *absent)
{
    switch (reg) {
    case 0: return m->local0;
    case 1: return m->local0_mask;
    case 2: return (uint8_t)(m->local1 | (m->vr_pending ? 0x80 : 0));  /* (bit 7: LG1's retrace) */
    case 3: return m->local1_mask;
    case 4: return 0;                                   /* map status: no VME */
    case 5: return m->map_mask0;
    case 6: return m->map_mask1;
    case 7: return m->int2_config;
    case 8: return 0;                                   /* (timer clear: write only; ours, 0) */
    case 9: return 0;                                   /* error status: no errors (ours) */
    case 12: case 13: case 14: case 15: {
        uint8_t v = pit8254_read(&m->pit, reg - 12, m->cpu.clk);
        return v;
    }
    default:
        note(m, DEV_INT2, pa, false);
        *absent = true;
        return 0;
    }
}

static void int2_write(ip12_t *m, int reg, uint32_t pa, uint8_t v)
{
    switch (reg) {
    case 1: m->local0_mask = v; break;
    case 3: m->local1_mask = v; break;
    case 5: m->map_mask0 = v; break;
    case 6: m->map_mask1 = v; break;
    case 7:                                             /* SCC clock and line selects, LEDs: kept; bit 3 */
        m->int2_config = v;
        if (!(v & 0x08)) {
            m->vr_pending = false;                      /* the retrace's latch cleared and held, active low:
                                                           IRIX's lightRetrace() acknowledges by writing bit 3
                                                           0 then 1, its retrace setup sets it before unmasking
                                                           local 1 bit 7 */
            update_irq(m);
        }
        break;
    case 8:                                             /* timer clear: bit 0 timer 0, bit 1 timer 1 */
        for (int i = 0; i < 2; i++) {
            if (v & (1u << i)) {
                m->timer[i] = false;
                m->timer_seen[i] = pit8254_rises(&m->pit, i, m->cpu.clk);
            }
        }
        soon(m);
        break;
    case 12: case 13: case 14: case 15:
        pit8254_write(&m->pit, reg - 12, v, m->cpu.clk);
        timers(m);
        soon(m);
        break;
    case 0: case 2: case 4: case 9:
        break;                                          /* (read only) */
    default:
        write_error(m, DEV_INT2, pa);
        return;
    }
    update_irq(m);
}

/* ---- The SCCs (0x1FB80D00, 0x1FB80D10): +3 channel B's control, +7 its
 * data, +0xB A's control, +0xF A's data. Z85130 ESCCs (escc.h): the PROM's
 * DUART test (its "Keyboard/Mouse diagnostic", 0xBFC05020) checks for one
 * through WR7' and runs the mouse's channel in local loopback; IRIX's
 * sduart driver fills the transmit FIFO when it finds one. The keyboard on
 * SCC 0's channel A, the mouse on B (sgikbd.h) ---- */

static void scc_irq(ip12_t *m)
{
    bool on = m->scc[0].z.irq || m->scc[1].z.irq;
    m->local0 = (uint8_t)((m->local0 & ~0x20) | (on ? 0x20 : 0));   /* local 0 bit 5: both DUARTs */
    update_irq(m);
}

static void scc0_irq(void *ctx, bool on)
{
    (void)on;
    scc_irq(ctx);
}

/* The WD33C93A's INTRQ: local 0 bit 2 */
static void scsi_irq(void *ctx, bool on)
{
    ip12_t *m = ctx;
    m->local0 = (uint8_t)((m->local0 & ~0x04) | (on ? 0x04 : 0));
    update_irq(m);
}

/* A character out on a line, its last bit sent (from inside the chip: the
 * keyboard takes it, nothing calls back into the SCC here)
 */
static void scc_tx(ip12_t *m, int line, uint8_t byte)
{
    if (line == IP12_KEYBOARD) {
        sgikbd_control(&m->kbd, byte, now_us(m));      /* (the mouse's line carries nothing back) */
    }
    if (m->cfg.serial_tx) {
        m->cfg.serial_tx(m->cfg.ctx, line, byte);
    }
}

static void scc0_tx(void *ctx, int channel, uint8_t byte)
{
    scc_tx(ctx, channel == Z8530_A ? IP12_KEYBOARD : IP12_MOUSE, byte);
}

static void scc1_tx(void *ctx, int channel, uint8_t byte)
{
    scc_tx(ctx, channel == Z8530_B ? IP12_PORT1 : IP12_PORT2, byte);
}

/* The keyboard's bytes and the mouse's next block onto their lines. A
 * receiver that isn't listening loses what the keyboard sends (as on the
 * line); the mouse holds its motion until its line is free and listened to
 */
static void scc_after(ip12_t *m)
{
    escc_t *e = &m->scc[0];
    uint8_t b;
    while (sgikbd_pop(&m->kbd, &b)) {
        if (escc_listening(e, Z8530_A)) {
            escc_receive(e, Z8530_A, b, m->cpu.clk);
        }
    }
    uint8_t block[5];
    if (escc_listening(e, Z8530_B) && escc_rx_idle(e, Z8530_B) && sgims_block(&m->mouse, block)) {
        for (int i = 0; i < 5; i++) {
            escc_receive(e, Z8530_B, block[i], m->cpu.clk);
        }
    }
}

static void line_of(int line, int *scc, int *ch)
{
    *scc = line == IP12_PORT1 || line == IP12_PORT2 ? 1 : 0;
    *ch = line == IP12_PORT1 || line == IP12_MOUSE ? Z8530_B : Z8530_A;
}

bool ip12_serial_input(ip12_t *m, int line, uint8_t byte)
{
    int scc, ch;
    line_of(line, &scc, &ch);
    bool ok = escc_receive(&m->scc[scc], ch, byte, m->cpu.clk);
    plan_events(m);
    return ok;
}

void ip12_serial_break(ip12_t *m, int line, bool on)
{
    int scc, ch;
    line_of(line, &scc, &ch);
    escc_set_lines(&m->scc[scc], ch, true, true, on, m->cpu.clk);
    plan_events(m);
}

void ip12_key(ip12_t *m, int code, bool down)
{
    sgikbd_key(&m->kbd, code, down, now_us(m));
    scc_after(m);
    plan_events(m);
}

void ip12_mouse(ip12_t *m, int dx, int dy, uint8_t buttons)
{
    sgims_move(&m->mouse, dx, dy, buttons);
    scc_after(m);
    plan_events(m);
}

/* ---- HPC1.5's SCSI DMA channel (NetBSD's hpcreg.h, hpcdma.c; MAME's
 * hpc1.cpp compared): 0x88 the byte count, 0x8C the current buffer, 0x90
 * the next descriptor, 0x94 the control register (0 resets the channel and
 * the WD33C93A, 1 flushes, 4 the direction: 1 to memory, 7 active).
 * Descriptors of three words: the byte count (13 bits), the buffer (28 bits;
 * bit 31 the end of the chain), the next descriptor. Writing the next
 * descriptor register loads the first; a buffer's last byte loads the next
 * one, or with the end of the chain the channel stops ---- */

#define HPC_SCSI_BC     (0x88 >> 2)
#define HPC_SCSI_CBP    (0x8C >> 2)
#define HPC_SCSI_NDBP   (0x90 >> 2)
#define HPC_SCSI_CTL    (0x94 >> 2)
#define SCSI_CTL_RESET  0x01u
#define SCSI_CTL_FLUSH  0x02u
#define SCSI_CTL_TO_MEM 0x10u
#define SCSI_CTL_ACTIVE 0x80u
#define HDD_EOX         0x80000000u

/* Bytes between memory and the channel; an address with no memory drops
 * writes and reads all ones (ours: the PIC's DMA errors aren't modelled)
 */
static void dma_copy_x(ip12_t *m, uint32_t pa, uint8_t *buf, uint32_t n, bool to_memory, bool defer);

static void dma_copy(ip12_t *m, uint32_t pa, uint8_t *buf, uint32_t n, bool to_memory)
{
    dma_copy_x(m, pa, buf, n, to_memory, false);
}

/* (defer: the DSP's DMA on the other core: the translated code it overwrote
   dropped by the CPU's thread, at the next ip12_dsp_quiesce()) */
static void dma_copy_x(ip12_t *m, uint32_t pa, uint8_t *buf, uint32_t n, bool to_memory, bool defer)
{
    while (n) {
        uint32_t off = pa & 0x3FFFFF, k = 0x400000 - off;
        k = k < n ? k : n;
        uint8_t *p = pa < 0x10000000u ? m->unit[pa >> 22] : NULL;
        if (p) {
            if (to_memory) {
                ram_copy_in(p, off, buf, k);
                if (!defer) {
                    mips_jit_invalidate(&m->cpu, pa, k);    /* (translated code there goes) */
                } else {
                    if (!m->hd.w_inval_hi || pa < m->hd.w_inval_lo) {
                        m->hd.w_inval_lo = pa;
                    }
                    if (pa + k > m->hd.w_inval_hi) {
                        m->hd.w_inval_hi = pa + k;
                    }
                }
            } else {
                ram_copy_out(buf, p, off, k);
            }
        } else {
            note(m, DEV_SCSI_DMA_NOWHERE, pa, to_memory);
            if (!to_memory) {
                memset(buf, 0xFF, k);
            }
        }
        pa += k;
        buf += k;
        n -= k;
    }
}

/* ---- The PIC's graphics DMA, as IRIX 5.3's Lg1PixelDma() (lg1.a's
 * light_dma.o, the only user seen) drives it: 0xA0000 the first
 * descriptor's physical address, a write of 0xA0100 starts the chain,
 * SYSID bit 3 says it's done (the kernel polls it up to 50000 times a
 * microsecond apart, then complains). A descriptor is five words in memory
 * (what the PIC loads into 0xA0004-0xA0014, MAME's names): the buffer's
 * physical address; a line's byte count with 0x2000 to memory (words read
 * from the GIO address) and 0x8000 the chain's last (lg1mkudmada() writes
 * a whole 4096-byte page as 0x40000000 with no count); the GIO address
 * (LG1's REX: a register with GO, RWAUX1's for pixels); the bytes skipped
 * after each line (31:16) and the lines less one (15:0, lg1multistride());
 * the next descriptor's address. The words move one at a time, at once
 * (ours: no time taken, no interrupt: the kernel polls) ---- */

static void gdma_word(ip12_t *m, uint32_t gio, uint32_t *w, bool read)
{
    if (gio >= 0x1F3F0000u && gio < 0x1F3F8000u && m->cfg.gfx) {
        if (read) {
            *w = lg1_read(m->cfg.gfx, gio & 0x7FFF, 4);
        } else {
            lg1_write(m->cfg.gfx, gio & 0x7FFF, 4, *w);
        }
    } else {
        note(m, DEV_GDMA, gio, !read);
        *w = 0xFFFFFFFFu;
    }
}

static void gdma_run(ip12_t *m)
{
    uint32_t d = m->gdma[0];
    m->sysid &= ~(SYSID_GDMA_DONE | SYSID_GDMA_ERR);
    for (int n = 0; n < 65536; n++) {                   /* (a chain that loops: given up; ours) */
        uint8_t desc[20];
        dma_copy(m, d, desc, sizeof(desc), false);
        uint32_t buf = be_get(desc, 4), ctl = be_get(desc + 4, 4), gio = be_get(desc + 8, 4);
        uint32_t skip = be_get(desc + 12, 2), lines = be_get(desc + 14, 2) + 1u;
        m->gdma[1] = buf;
        m->gdma[2] = ctl;
        m->gdma[3] = gio;
        m->gdma[4] = be_get(desc + 12, 4);
        m->gdma[5] = be_get(desc + 16, 4);
        uint32_t count = (ctl & 0x40000000u) ? 4096 : ctl & 0x1FFF;
        bool to_memory = (ctl & 0x2000) != 0;
        for (uint32_t l = 0; l < lines; l++) {
            for (uint32_t i = 0; i < count; i += 4) {
                uint32_t k = count - i < 4 ? count - i : 4;
                uint8_t b[4] = { 0, 0, 0, 0 };
                uint32_t w;
                if (to_memory) {
                    gdma_word(m, gio, &w, true);
                    be_put(b, 4, w);
                    dma_copy(m, buf + i, b, k, true);
                } else {
                    dma_copy(m, buf + i, b, k, false);
                    w = be_get(b, 4);
                    gdma_word(m, gio, &w, false);
                }
            }
            buf += count + skip;
        }
        if (ctl & 0x8000) {
            break;
        }
        d = be_get(desc + 16, 4);
    }
    m->sysid |= SYSID_GDMA_DONE;
}

static uint32_t phys_word(ip12_t *m, uint32_t pa)
{
    uint8_t b[4];
    dma_copy(m, pa & 0x0FFFFFFCu, b, 4, false);
    return be_get(b, 4);
}

static void scsi_descriptor(ip12_t *m, uint32_t pa)
{
    uint32_t *r = m->hpc_regs;
    r[HPC_SCSI_BC] = phys_word(m, pa) & 0x1FFF;
    r[HPC_SCSI_CBP] = phys_word(m, pa + 4) & (HDD_EOX | 0x0FFFFFFFu);
    r[HPC_SCSI_NDBP] = phys_word(m, pa + 8) & 0x0FFFFFFFu;
}

/* The WD33C93A's DRQ served: up to n bytes along the chain */
static uint32_t scsi_dma(void *ctx, bool to_memory, uint8_t *buf, uint32_t n)
{
    ip12_t *m = ctx;
    uint32_t *r = m->hpc_regs;
    uint32_t done = 0;
    int empty = 0;
    if ((r[HPC_SCSI_CTL] & SCSI_CTL_ACTIVE) && ((r[HPC_SCSI_CTL] & SCSI_CTL_TO_MEM) != 0) != to_memory) {
        note(m, DEV_SCSI_DMA_DIR, r[HPC_SCSI_CBP], !to_memory);
        return 0;
    }
    while (done < n && (r[HPC_SCSI_CTL] & SCSI_CTL_ACTIVE)) {
        uint32_t bc = r[HPC_SCSI_BC];
        if (bc == 0) {                                  /* an empty buffer: the next, or the chain's end */
            if ((r[HPC_SCSI_CBP] & HDD_EOX) || ++empty > 64) {
                r[HPC_SCSI_CTL] &= ~SCSI_CTL_ACTIVE;
                break;
            }
            scsi_descriptor(m, r[HPC_SCSI_NDBP]);
            continue;
        }
        uint32_t k = n - done < bc ? n - done : bc;
        uint32_t cbp = r[HPC_SCSI_CBP];
        dma_copy(m, cbp & 0x0FFFFFFFu, buf + done, k, to_memory);
        r[HPC_SCSI_CBP] = (cbp & HDD_EOX) | ((cbp + k) & 0x0FFFFFFFu);
        r[HPC_SCSI_BC] = bc - k;
        done += k;
        if (bc == k) {
            if (cbp & HDD_EOX) {
                r[HPC_SCSI_CTL] &= ~SCSI_CTL_ACTIVE;
            } else {
                scsi_descriptor(m, r[HPC_SCSI_NDBP]);
            }
        }
    }
    return done;
}

static void scsi_dma_write(ip12_t *m, uint32_t reg, uint32_t v)
{
    uint32_t *r = m->hpc_regs;
    switch (reg) {
    case HPC_SCSI_NDBP:
        scsi_descriptor(m, v & 0x0FFFFFFFu);
        break;
    case HPC_SCSI_CTL:
        if (v & SCSI_CTL_RESET) {                       /* the channel and the WD33C93A (its MR-) */
            r[HPC_SCSI_CTL] = 0;
            wd33c93_reset(&m->scsi, m->cpu.clk);
            return;
        }
        if (v & SCSI_CTL_FLUSH) {                       /* the FIFO drained (our bytes are in memory): it stops */
            v &= ~(SCSI_CTL_FLUSH | SCSI_CTL_ACTIVE);
        }
        r[HPC_SCSI_CTL] = v;
        break;
    default:
        r[reg] = v;
        break;
    }
    if (r[HPC_SCSI_CTL] & SCSI_CTL_ACTIVE) {
        wd33c93_dma_ready(&m->scsi, m->cpu.clk);
    }
}

static void scsi_trace_cdb(void *ctx, int id, const uint8_t *cdb, int len)
{
    ip12_t *m = ctx;
    if (m->scsi_trace && m->cfg.log) {
        char text[96];
        int n = snprintf(text, sizeof(text), "scsi %d:", id);
        for (int i = 0; i < len && n < (int)sizeof(text) - 4; i++) {
            n += snprintf(text + n, sizeof(text) - (size_t)n, " %02X", cdb[i]);
        }
        snprintf(text + n, sizeof(text) - (size_t)n, " (PC %08X)", (unsigned)m->cpu.pc);
        m->cfg.log(m->cfg.ctx, text);
    }
}

static void scsi_trace_int(void *ctx, uint8_t status)
{
    ip12_t *m = ctx;
    if (m->scsi_trace && m->cfg.log) {
        logf_(m, "scsi interrupt %02X (target status %02X)", status, m->scsi.reg[0x0F]);
    }
}

/* ---- HPC1.5's Ethernet channels and the Seeq 8003 (NetBSD's if_sq.c and
 * hpcreg.h for HPC1): transmit 0x0C the current buffer, 0x10 the next
 * descriptor, 0x14 the byte count, 0x20 the current descriptor, 0x24/0x28
 * the current and previous first buffers, 0x34 its control (22 active,
 * 23:16 the Seeq's transmit status); receive 0x38 its control (14 active,
 * 15:8 the receive status), 0x48 the byte count, 0x4C the buffer, 0x50 the
 * next descriptor, 0x54 the current one; 0x3C the Ethernet control (0
 * resets the chip and the channels, 1 the interrupt pending, written 1 to
 * clear; 2 and 3 kept: NetBSD calls 2 external loopback, MAME "normal").
 * Transmit descriptors: the byte count (13 bits; 31 the end of a packet, 15
 * an interrupt when done), the buffer (31 the end of the chain), the next
 * descriptor; the channel leaves the next descriptor register at the first
 * one it hasn't done, the current one at the last it did (IRIX's if_ec2
 * reclaims up to there). A frame goes out at once, with no collision, to
 * the host (net_send).
 * Receive descriptors, as IRIX 5.3's if_ec2.o fills and reads them: the
 * byte count (13 bits: the buffer's size, written back as what's left; 31
 * set by the driver while the HPC may fill it, cleared when it has), the
 * buffer (31 the end of the chain), the next. A frame fills one buffer: two
 * bytes the driver skips, the frame, the Seeq's status byte (IRIX: length =
 * size - 3 - left, the status after the frame). The channel then sits at
 * the next descriptor, the current one (0x54) the buffer it filled; after
 * the chain's end it stops (IRIX restarts it from 0x54's next). The
 * receive status shows in 0x38 bits 15:8. A frame with no buffer waits
 * (the host offers it again: ours, no overflow modelled).
 * The interrupt: INT2's local 0 bit 3, at once after each received frame.
 * 0x2C delays it (a count of 30 ns; bit 24 set: no delay): IRIX's seeq_init
 * writes 0x01000000, and ec_rcvint_delay's 13333 (~0.4 ms) only in the
 * promiscuous mode it falls back to after overflows. Taken for "receive
 * interrupt off" first, received frames waited for the next interrupt of
 * another kind: pings of ~1 s. The delay isn't modelled ---- */

#define HPC_ENX_CBUF    (0x0C >> 2)
#define HPC_ENX_NDBP    (0x10 >> 2)
#define HPC_ENX_BC      (0x14 >> 2)
#define HPC_ENX_CDP     (0x20 >> 2)
#define HPC_ENX_CTL     (0x34 >> 2)
#define HPC_ENR_CTL     (0x38 >> 2)
#define HPC_EN_RESET    (0x3C >> 2)
#define HPC_ENR_BC      (0x48 >> 2)
#define HPC_ENR_CBP     (0x4C >> 2)
#define HPC_ENR_NDBP    (0x50 >> 2)
#define HPC_ENR_CDP     (0x54 >> 2)
#define HDD_RX_HPC      0x80000000u     /* (a receive descriptor's: the HPC may fill it) */
#define ENX_ACTIVE      0x00400000u
#define ENR_ACTIVE      0x00004000u
#define HDD_EOP         0x80000000u
#define HDD_INTR        0x00008000u

static void enet_irq(ip12_t *m)
{
    if (seeq8003_int(&m->seeq)) {
        m->enet_pending = true;
    }
    uint8_t l0 = (uint8_t)((m->local0 & ~0x08) | (m->enet_pending ? 0x08 : 0));
    if (l0 != m->local0) {
        m->local0 = l0;
        update_irq(m);
    }
}

static void enet_transmit(ip12_t *m)
{
    uint32_t *r = m->hpc_regs;
    for (int guard = 0; (r[HPC_ENX_CTL] & ENX_ACTIVE) && guard < 4096; guard++) {
        uint32_t d = r[HPC_ENX_NDBP] & 0x0FFFFFFFu;
        uint32_t ctl = phys_word(m, d), buf = phys_word(m, d + 4), next = phys_word(m, d + 8);
        uint32_t n = ctl & 0x1FFF;
        r[HPC_ENX_CDP] = d;
        r[HPC_ENX_CBUF] = (buf & HDD_EOX) | ((buf + n) & 0x0FFFFFFFu);
        r[HPC_ENX_BC] = 0;
        r[HPC_ENX_NDBP] = next & 0x0FFFFFFFu;
        if (m->cfg.net_buf && m->enet_frame + n <= IP12_ENET_MAX) {
            dma_copy(m, buf & 0x0FFFFFFFu, m->cfg.net_buf + m->enet_frame, n, false);
        }
        m->enet_frame += n;
        if (ctl & HDD_EOP) {                            /* the frame out on the wire */
            if (m->cfg.net_send && m->cfg.net_buf && m->enet_frame >= 14 && m->enet_frame <= IP12_ENET_MAX) {
                m->cfg.net_send(m->cfg.ctx, m->cfg.net_buf, (int)m->enet_frame);
            }
            /* the HPC reads the Seeq's transmit status at the frame's end
               (its copy is 0x34's bits 23:16): the Seeq's interrupt ends
               there. IRIX's if_ec2 enables all four (0x0F) and reads only
               0x34: a status left unread interrupted for ever (ours) */
            seeq8003_frame_sent(&m->seeq, SEEQ_TXSTAT_GOOD);
            m->enet_tx_status = (uint8_t)(seeq8003_read(&m->seeq, 7) & 0x0F);
            m->enet_frames++;
            m->enet_frame = 0;
        }
        if (ctl & HDD_INTR) {
            m->enet_pending = true;
        }
        if (buf & HDD_EOX) {
            r[HPC_ENX_CTL] &= ~ENX_ACTIVE;
        }
    }
    enet_irq(m);
}

int ip12_net_receive(ip12_t *m, const uint8_t *frame, int len)
{
    uint32_t *r = m->hpc_regs;
    if (len < 14 || len > IP12_ENET_MAX || (r[HPC_EN_RESET] & 0x01) || !seeq8003_accepts(&m->seeq, frame)) {
        return IP12_NET_DROPPED;
    }
    if (!(r[HPC_ENR_CTL] & ENR_ACTIVE)) {
        return IP12_NET_BUSY;
    }
    uint32_t d = r[HPC_ENR_NDBP] & 0x0FFFFFFFu;
    uint32_t ctl = phys_word(m, d), buf = phys_word(m, d + 4), next = phys_word(m, d + 8);
    uint32_t size = ctl & 0x1FFF, n = len < 60 ? 60 : (uint32_t)len;
    if (!(ctl & HDD_RX_HPC) || size < n + 3) {
        return IP12_NET_BUSY;                           /* (not the HPC's to fill, or too small: ours) */
    }
    static const uint8_t zero[60];
    uint32_t pa = buf & 0x0FFFFFFFu;
    uint8_t status = SEEQ_RXSTAT_GOOD | SEEQ_RXSTAT_EOF;
    dma_copy(m, pa, (uint8_t *)zero, 2, true);          /* (the two bytes IRIX skips) */
    dma_copy(m, pa + 2, (uint8_t *)frame, (uint32_t)len, true);
    if ((uint32_t)len < n) {
        dma_copy(m, pa + 2 + (uint32_t)len, (uint8_t *)zero, n - (uint32_t)len, true);
    }
    dma_copy(m, pa + 2 + n, &status, 1, true);
    uint32_t left = size - (n + 3);
    uint8_t w[4];
    be_put(w, 4, (ctl & ~(HDD_RX_HPC | 0x1FFFu)) | left);
    dma_copy(m, d, w, 4, true);
    r[HPC_ENR_CDP] = d;
    r[HPC_ENR_CBP] = (buf & HDD_EOX) | ((pa + n + 3) & 0x0FFFFFFFu);
    r[HPC_ENR_BC] = left;
    r[HPC_ENR_NDBP] = next & 0x0FFFFFFFu;
    seeq8003_frame_received(&m->seeq, status);
    m->enet_rx_status = status;
    m->enet_rx_frames++;
    if (buf & HDD_EOX) {
        r[HPC_ENR_CTL] &= ~ENR_ACTIVE;                  /* (the chain's end: stopped) */
    }
    m->enet_pending = true;                             /* (at once: 0x2C's delay not modelled) */
    enet_irq(m);
    return IP12_NET_TAKEN;
}

static uint32_t enet_read(ip12_t *m, uint32_t reg)
{
    uint32_t *r = m->hpc_regs;
    switch (reg) {
    case HPC_ENX_CTL:
        return (r[reg] & ENX_ACTIVE) | (uint32_t)m->enet_tx_status << 16;
    case HPC_ENR_CTL:
        return (r[reg] & ENR_ACTIVE) | (uint32_t)m->enet_rx_status << 8;
    case HPC_EN_RESET:
        return (r[reg] & 0x0C) | (m->enet_pending ? 0x02 : 0) | (r[reg] & 0x01);
    default:
        return r[reg];
    }
}

static void enet_write(ip12_t *m, uint32_t reg, uint32_t v)
{
    uint32_t *r = m->hpc_regs;
    switch (reg) {
    case HPC_ENX_CTL:
        r[reg] = v & ENX_ACTIVE;
        if (v & ENX_ACTIVE) {
            enet_transmit(m);
        }
        return;
    case HPC_ENR_CTL:
        r[reg] = v & ENR_ACTIVE;                        /* (armed: the host's frames come in ip12_net_receive()) */
        return;
    case HPC_EN_RESET:
        if (v & 0x01) {                                 /* the chip and both channels */
            seeq8003_reset(&m->seeq);
            r[HPC_ENX_CTL] = r[HPC_ENR_CTL] = 0;
            m->enet_tx_status = m->enet_rx_status = 0;
            m->enet_frame = 0;
        }
        if (v & 0x02) {
            m->enet_pending = false;
        }
        r[reg] = v & 0x0D;
        enet_irq(m);
        return;
    default:
        r[reg] = v;
        return;
    }
}

/* ---- HPC1.5 (0x1FB80000) and its PBUS ---- */

/* The aux register's EEPROM lines: 0 PRE (and the console LED), 1 CS, 2
 * SK, 3 DI; 4 DO read back. W is tied high (ours: the PROM writes the NVRAM)
 */
static void aux_write(ip12_t *m, uint8_t v)
{
    m->aux = v & 0x0F;
    eeprom93cs56_pins(&m->eeprom, v & 2, v & 4, v & 8, v & 1, true, m->cpu.clk);
}

static uint8_t aux_read(ip12_t *m)
{
    return (uint8_t)(m->aux | (eeprom93cs56_q(&m->eeprom, m->cpu.clk) ? 0x10 : 0));
}

/* ---- The DSP56001 behind HPC1.5's DSP interface (docs/hardware.md, "The
 * DSP56001"; how IRIX 5.3 and the PROM drive it: its driver hdsp.o, its
 * loader dsploader, its program hdsp.lod and the PROM's own, read there).
 *
 * The SRAM: 32K words both share. The CPU sees one a 32-bit word at
 * 0x1FBE0000 (the low 24 bits); the DSP in all its external space (A15 not
 * decoded: ours), Y: straight (Y:$8000 = word 0), X: and P: with A14
 * inverted (P:$E000 = word $2000: where the PROM and dsploader put the
 * program, X:$C000 = word 0), as dsploader's getsgiaddress() maps .LOD
 * addresses. Y:$FFC0-$FFFF is I/O: $FFE0 + i the interface's register at
 * 0x1FB80180 + 4i, $FFFC/$FFFD the headphone MDACs (0x1FB80D30/D34).
 *
 * The registers: DMAWDCNT, GIOADDL/M, PBUSADD, DMACTRL, HANDTX, HANDRX,
 * MISCSR and BURSTCTL are one register both sides read and write; COUNTER
 * counts DSP time; 0x1A0/0x1A4 are the CPU's interrupt status and mask,
 * Y:$FFE8-$FFEB the DSP's (the two can't be one: the CPU sets its mask to
 * 6, the DSP its to $E1, and each needs its own). Status bits are cleared
 * by writing 0 to them, 1 leaves a bit alone (both drivers write ~bit).
 * - the CPU's (INT2 local 1 bit 4 while status & mask): bit 1 the DSP wrote
 *   HANDTX, bit 2 it read HANDRX, bit 0 a DMA ended;
 * - the DSP's (IRQA while status & mask, a level): bit 0 a DMA ended, bit 5
 *   the CPU read HANDTX (hdsp.lod sends its next queued value then), bit 7
 *   INTPOL's bit 7 rose (hdsp.lod's E591 writes 0 then $80 to give way to
 *   its scheduler). Bit 6 (where-is-the-DSP: SSH into SRAM word 0) has no
 *   source anyone uses: never set (ours).
 * - MISCSR: bit 0 holds the DSP in reset (the CPU's 9 and 8; the DSP's
 *   writes keep it); bit 6 set: DMA to main memory sign-extends the 24-bit
 *   words to 32 (the DSP's $48 for the audio rings, 8 for the command
 *   rings: zeros). Bit 3 (32K) changes nothing here: the PROM loads past 8K
 *   with it clear.
 * - The DMA (DMACTRL bit 0 starts it, bit 1 set: SRAM to main memory):
 *   DMAWDCNT words between the physical byte address GIOADDM:GIOADDL (32-bit
 *   big-endian words, their low 24 bits to the SRAM) and SRAM word PBUSADD
 *   (the DSP's Y: address). It takes 16 + 3 DSP clocks a word (ours), then
 *   sets both status bits 0 and clears GO.
 * - COUNTER: the DSP's clocks / 512 (39 kHz; ours: its rate isn't known,
 *   and hdsp.lod measures it against its own clock to pace its 1 ms
 *   rounds). A read from the same instruction as the last with no other
 *   I/O between (a poll) waits for the next tick: the main loop's wait for
 *   its round comes to ~40 turns a round.
 *
 * The audio chip on port B (an SGI part: input select and attenuation, the
 * two sample clocks, AES channel status): PB12-8 its register, PB7-0 data,
 * PB13 /RD, PB14 /WR (written on its fall). Register 5 reads the revision,
 * bit 7 clear (the PROM's presence test; 10, ours); 8 reads $F3 (events 2
 * and 3 pending, which hdsp.lod's init waits for; /IRQB never asserted: no
 * AES input); the others read back. Register 10 sets the converters' rate:
 * bits 3-2 the base (0 48 kHz, 1 44.1 kHz, 3 the AES input's clock: 48 kHz
 * here), bit 1 x 2/3, bits 6-4 divide by 1-8 (hdsp.h's HDSP_RATE_*).
 * Register 9 (the input's rate) isn't followed: the SSI receives at the
 * output's rate, silence.
 *
 * The converters: the SSI's frame sync and clock from outside, one 24-bit
 * word a frame, two frames a stereo sample (the first word after TE left:
 * IRIX's interleaving), the sample bits 23-8; scaled for the speaker by the
 * MDACs, Y:$FFFD left and $FFFC right (IRIX's left gain goes to $FFFD), 0-255
 * linear.
 */

#define DSP_COUNTER_SHIFT   9
#define DSP_QUANTUM_US      1000                        /* the DSP run up to the CPU at least this often */
#define DSP_DMA_CLOCKS(n)   (16u + 3u * (n))
#define DSP_CHIP_REV        10
#define DSP_SSI_TE          0x1000                      /* CRB's TE */

enum { HD_DMAWDCNT, HD_GIOADDL, HD_GIOADDM, HD_PBUSADD, HD_DMACTRL, HD_COUNTER, HD_HANDTX, HD_HANDRX,
       HD_INTSTAT, HD_INTMASK, HD_INTCONF, HD_INTPOL, HD_MISCSR, HD_BURSTCTL };

static inline uint32_t hd_counter(uint64_t clk)
{
    return (uint32_t)(clk >> DSP_COUNTER_SHIFT) & 0xFFFFFFu;
}

static void hd_cpu_irq(ip12_t *m)
{
    uint8_t l1 = (m->hd.cintstat & m->hd.cintmask) ? (uint8_t)(m->local1 | 0x10) : (uint8_t)(m->local1 & ~0x10);
    if (l1 != m->local1) {
        m->local1 = l1;
        update_irq(m);
    }
}

/* cintstat changed by the DSP's side: the CPU's interrupt now, or (the DSP on
 * the other core) at the CPU's next look */
static void hd_dsp_irq(ip12_t *m)
{
    if (m->hd.w_running) {
        m->hd.w_irq = true;
    } else {
        hd_cpu_irq(m);
    }
}

static void hd_irqa(ip12_t *m)
{
    dsp56k_set_irqa(m->cfg.dsp, (m->hd.intstat & m->hd.intmask) != 0);
}

static void hd_ssi_slot(void *ctx);

/* The converters' rate from the audio chip's register 10: the SSI's words
 * at twice it (the DSP core's frame clock) */
static void hd_rate(ip12_t *m)
{
    uint8_t c = m->hd.chip[10];
    unsigned base = ((c >> 2) & 3) == 1 ? 44100 : 48000;
    if (c & 2) {
        base = base * 2 / 3;
    }
    unsigned rate = base / (((c >> 4) & 7) + 1u);
    dsp56k_t *d = m->cfg.dsp;
    if (rate != m->hd.rate || (d && d->frame != hd_ssi_slot)) {
        m->hd.rate = rate;
        m->hd.slot_step = ((uint64_t)IP12_DSP_HZ << 32) / (2u * rate);
        if (d) {                                        /* (the next word where it was due, then the new rate) */
            dsp56k_ssi_frames(d, hd_ssi_slot, d->frame ? d->frame_next : d->clk + (m->hd.slot_step >> 32),
                              m->hd.slot_step);
        }
    }
}

static void hd_chip_write(ip12_t *m, unsigned reg, uint8_t v)
{
    m->hd.chip[reg & 31] = v;
    if (reg == 10) {
        hd_rate(m);
    }
}

static uint8_t hd_chip_read(ip12_t *m, unsigned reg)
{
    switch (reg) {
    case 5: return DSP_CHIP_REV;
    case 8: return 0xF3;
    default: return m->hd.chip[reg & 31];
    }
}

static void hd_port_out(void *ctx, int port, uint16_t levels, uint16_t ddr)
{
    ip12_t *m = ctx;
    (void)ddr;
    if (port == 0) {
        uint16_t old = m->hd.pb;
        m->hd.pb = levels;
        if ((old & 0x4000) && !(levels & 0x4000)) {
            hd_chip_write(m, (levels >> 8) & 0x1F, (uint8_t)levels);
        }
    }
}

static uint16_t hd_port_in(void *ctx, int port)
{
    ip12_t *m = ctx;
    if (port != 0) {
        return 0xFFFF;                                  /* (port C's GPIO pins: nothing there) */
    }
    uint16_t v = m->hd.pb;
    if (!(v & 0x2000)) {
        v = (uint16_t)((v & 0xFF00) | hd_chip_read(m, (v >> 8) & 0x1F));
    }
    return v;
}

static void hd_dma_finish(ip12_t *m)
{
    m->hd.dma_busy = false;
    uint32_t n = m->hd.reg[HD_DMAWDCNT] & 0xFFFF;
    uint32_t pa = (m->hd.reg[HD_GIOADDM] & 0xFFFF) << 16 | (m->hd.reg[HD_GIOADDL] & 0xFFFF);
    uint32_t w = m->hd.reg[HD_PBUSADD];
    bool to_memory = (m->hd.reg[HD_DMACTRL] & 2) != 0, sign = (m->hd.reg[HD_MISCSR] & 0x40) != 0;
    uint32_t *sram = m->cfg.sram;
    uint8_t buf[256];
    while (n) {
        uint32_t k = n < 64 ? n : 64;
        if (to_memory) {
            for (uint32_t i = 0; i < k; i++) {
                uint32_t v = sram[(w + i) & (IP12_SRAM_WORDS - 1)];
                be_put(buf + 4 * i, 4, sign && (v & 0x800000) ? v | 0xFF000000u : v);
            }
            dma_copy_x(m, pa, buf, 4 * k, true, m->hd.w_running);
        } else {
            dma_copy_x(m, pa, buf, 4 * k, false, m->hd.w_running);
            for (uint32_t i = 0; i < k; i++) {
                sram[(w + i) & (IP12_SRAM_WORDS - 1)] = be_get(buf + 4 * i, 4) & 0xFFFFFFu;
            }
            uint32_t at = w & (IP12_SRAM_WORDS - 1), part = k < IP12_SRAM_WORDS - at ? k : IP12_SRAM_WORDS - at;
            dsp56k_wrote(m->cfg.dsp, sram + at, part);  /* (the translator's blocks from them go) */
            if (part < k) {
                dsp56k_wrote(m->cfg.dsp, sram, k - part);
            }
        }
        pa += 4 * k;
        w += k;
        n -= k;
    }
    m->hd.reg[HD_DMACTRL] &= ~1u;
    m->hd.dmas++;
    m->hd.intstat |= 1;
    m->hd.cintstat |= 1;
    hd_irqa(m);
    hd_dsp_irq(m);
}

/* IRIX's hdsp.lod waits for its next round (1 ms) polling the COUNTER until
 * it passes A (P:$E164 in IRIX 5.3's):
 *     CLR B / MOVE Y:$FFE5,B1 / SUB A,B / MOVE B1,B / TST B / JLT (back)
 * B1 is COUNTER - A1 - (A0 != 0) as 24 bits, the loop leaves once that is
 * positive. With the SSI's two interrupts a word coming back to it, a turn
 * ran every word: most of what the DSP ran while IRIX idled (2026-12-08:
 * half the Tab5's speed). Its words matched around the read (the PC is
 * past the MOVE's two), the core waits at its start until the tick that
 * ends it (dsp56k_idle_until()); any other code runs as it is.
 */
static const uint32_t hd_wait_words[7] = { 0x20001B, 0x5DF000, 0x00FFE5, 0x20001C, 0x21AF00, 0x20000B, 0x0AF0A9 };

static void hd_counter_wait(dsp56k_t *d, uint32_t v, uint64_t now)
{
    uint16_t head = (uint16_t)(d->pc - 3);
    for (unsigned i = 0; i < 7; i++) {
        if (dsp56k_peek(d, DSP56K_P, (uint16_t)(head + i)) != hd_wait_words[i]) {
            return;
        }
    }
    if (dsp56k_peek(d, DSP56K_P, (uint16_t)(head + 7)) != head) {
        return;
    }
    int64_t a = dsp56k_acc(d, 0);
    uint32_t a0 = (uint32_t)a & 0xFFFFFFu, a1 = (uint32_t)(a >> 24) & 0xFFFFFFu;
    uint32_t b1 = (v - a1 - (a0 != 0)) & 0xFFFFFFu;
    if (b1 & 0x800000u) {                               /* (else it leaves this turn) */
        uint64_t tick = (now >> DSP_COUNTER_SHIFT) + (0x1000000u - b1);
        dsp56k_idle_until(d, head, tick << DSP_COUNTER_SHIFT);
    }
}

/* A register from the DSP's side (Y:$FFE0 + i) */
static uint32_t hd_dsp_read(ip12_t *m, unsigned i)
{
    dsp56k_t *d = m->cfg.dsp;
    if (i == HD_COUNTER) {
        uint64_t now = d->clk + d->cyc;
        if (d->pc == m->hd.counter_pc && m->hd.io_seq == m->hd.counter_seq) {
            uint64_t to = ((now >> DSP_COUNTER_SHIFT) + 1) << DSP_COUNTER_SHIFT;
            if (d->until < to) {
                to = d->until;                          /* (not past the run's end) */
            }
            if (to > now) {
                d->wait += (uint32_t)(to - now);        /* (a poll: on to the next tick or the run's end) */
                now = to;
            }
        }
        m->hd.counter_pc = d->pc;
        m->hd.counter_seq = m->hd.io_seq;
        uint32_t v = hd_counter(now);
        hd_counter_wait(d, v, now);
        return v;
    }
    m->hd.io_seq++;
    switch (i) {
    case HD_HANDRX:
        m->hd.cintstat |= 4;
        hd_dsp_irq(m);
        return m->hd.reg[i];
    case HD_INTSTAT: return m->hd.intstat;
    case HD_INTMASK: return m->hd.intmask;
    case HD_INTCONF: return m->hd.intconf;
    case HD_INTPOL: return m->hd.intpol;
    default: return m->hd.reg[i];
    }
}

static void hd_dsp_write(ip12_t *m, unsigned i, uint32_t v)
{
    dsp56k_t *d = m->cfg.dsp;
    m->hd.io_seq++;
    switch (i) {
    case HD_COUNTER:
        return;
    case HD_DMACTRL:
        m->hd.reg[i] = v;
        if (v & 1) {
            m->hd.dma_busy = true;
            m->hd.dma_due = d->clk + d->cyc + DSP_DMA_CLOCKS(m->hd.reg[HD_DMAWDCNT] & 0xFFFF);
            dsp56k_end_run_at(d, m->hd.dma_due);        /* (the run ends where it does) */
        }
        return;
    case HD_HANDTX:
        m->hd.reg[i] = v;
        m->hd.handtx++;
        m->hd.cintstat |= 2;
        hd_dsp_irq(m);
        return;
    case HD_INTSTAT: m->hd.intstat &= (uint16_t)v; break;
    case HD_INTMASK: m->hd.intmask = (uint16_t)v; break;
    case HD_INTCONF: m->hd.intconf = (uint16_t)v; return;
    case HD_INTPOL:
        if (~m->hd.intpol & v & 0x80) {
            m->hd.intstat |= 0x80;
        }
        m->hd.intpol = (uint16_t)v;
        break;
    case HD_MISCSR:
        m->hd.reg[i] = (v & ~1u) | (m->hd.reg[i] & 1);
        return;
    default:
        m->hd.reg[i] = v;
        return;
    }
    hd_irqa(m);
}

/* Y:$FF00-$FFFF: the SRAM's last 192 words, then I/O */
static uint32_t hd_bus_read(void *ctx, int space, uint16_t a)
{
    ip12_t *m = ctx;
    if (space != DSP56K_Y || a < 0xFFC0) {
        return m->cfg.sram[a & (IP12_SRAM_WORDS - 1)];
    }
    if (a >= 0xFFE0 && a < 0xFFEE) {
        return hd_dsp_read(m, a - 0xFFE0);
    }
    m->hd.io_seq++;
    if (a == 0xFFFC || a == 0xFFFD) {
        return m->mdac[a & 3];
    }
    note(m, DEV_DSP_IO, a, false);
    return 0;
}

static void hd_bus_write(void *ctx, int space, uint16_t a, uint32_t v)
{
    ip12_t *m = ctx;
    if (space != DSP56K_Y || a < 0xFFC0) {
        uint32_t *r = &m->cfg.sram[a & (IP12_SRAM_WORDS - 1)];
        *r = v & 0xFFFFFFu;
        dsp56k_wrote(m->cfg.dsp, r, 1);                 /* (Y:$FF00-$FFBF: the SRAM's P:$3F00 too) */
        return;
    }
    if (a >= 0xFFE0 && a < 0xFFEE) {
        hd_dsp_write(m, a - 0xFFE0, v);
        return;
    }
    m->hd.io_seq++;
    if (a == 0xFFFC || a == 0xFFFD) {
        m->mdac[a & 3] = (uint8_t)v;
        return;
    }
    note(m, DEV_DSP_IO, a, true);
}


/* A word to the converters: a stereo frame every second one (the DSP core's
 * frame clock, dsp56k_ssi_frames(): inside its runs) */
static void hd_ssi_slot(void *ctx)
{
    ip12_t *m = ctx;
    dsp56k_t *d = m->cfg.dsp;
    unsigned f;
    uint32_t tx = dsp56k_ssi_slot(d, 0, DSP56K_SSI_RX_VALID | DSP56K_SSI_FIRST, &f);
    if (!(d->ssi.crb & DSP_SSI_TE) || !(d->pcc & 0x1F8)) {
        m->hd.words = 0;
    } else if (f & DSP56K_SSI_TX_VALID) {
        int16_t s = (int16_t)(uint16_t)(tx >> 8);
        if (!(m->hd.words++ & 1)) {
            m->hd.left = s;
        } else if (m->cfg.audio_buf) {
            uint32_t in = m->hd.audio_in;
            if (in - __atomic_load_n(&m->hd.audio_out, __ATOMIC_ACQUIRE) >= IP12_AUDIO_FRAMES) {
                if (m->hd.w_running) {
                    goto full;                          /* (the reader's index is the CPU's: the newest goes) */
                }
                m->hd.audio_out++;                      /* (nobody takes them: the oldest goes) */
            }
            int16_t *p = m->cfg.audio_buf + 2 * (in & (IP12_AUDIO_FRAMES - 1));
            p[0] = (int16_t)((m->hd.left * m->mdac[1]) >> 8);
            p[1] = (int16_t)((s * m->mdac[0]) >> 8);
            __atomic_store_n(&m->hd.audio_in, in + 1, __ATOMIC_RELEASE);   /* (read on the CPU's thread) */
        full:;
        }
    }
}


/* The DSP's instructions one at a time, logged (ip12_t.dsp_trace) or
 * counted by address (ip12_t.dsp_prof) */
static void dsp_trace(ip12_t *m, uint64_t stop)
{
    dsp56k_t *d = m->cfg.dsp;
    while (m->dsp_prof && !m->dsp_trace && d->clk < d->until) {
        m->dsp_prof[d->pc & 0xFFFF]++;
        dsp56k_step(d);
    }
    while (d->clk < d->until && m->dsp_trace) {
        char dis[64], text[160];
        dsp56k_disassemble(d, d->pc, dis, sizeof(dis));
        snprintf(text, sizeof(text), "dsp %10llu %04X %-32s SR %04X SP %02X LA %04X LC %04X A1 %06X B1 %06X",
                 (unsigned long long)d->clk, d->pc, dis, d->sr, d->sp, d->la, d->lc,
                 (unsigned)(dsp56k_acc(d, 0) >> 24) & 0xFFFFFFu, (unsigned)(dsp56k_acc(d, 1) >> 24) & 0xFFFFFFu);
        if (m->cfg.log) {
            m->cfg.log(m->cfg.ctx, text);
        }
        dsp56k_step(d);
        m->dsp_trace--;
    }
    if (d->clk < stop) {
        dsp56k_run(d);
    }
}

/* The DSP run up to `target` (its clocks): the DMA's end on time, the SSI's
 * words inside the core's runs (hd_ssi_slot()) */
static void dsp_run_to(ip12_t *m, uint64_t target)
{
    dsp56k_t *d = m->cfg.dsp;
    while (d->clk < target) {
        if (d->in_reset) {
            d->until = target;
            dsp56k_run(d);                              /* (its words dropped meanwhile) */
            m->hd.words = 0;
            return;
        }
        uint64_t stop = target;
        if (m->hd.dma_busy && m->hd.dma_due < stop) {
            stop = m->hd.dma_due;
        }
        if (d->clk < stop) {
            d->until = stop;
            if (m->dsp_trace || m->dsp_prof) {
                dsp_trace(m, stop);
            } else {
                dsp56k_run(d);
            }
        }
        if (m->hd.dma_busy && d->clk >= m->hd.dma_due) {
            hd_dma_finish(m);
        }
    }
    if (d->clk >= d->frame_next) {
        dsp56k_ssi_frames_due(d);                       /* (the last instruction's: before the CPU looks) */
    }
}


/* ---- The DSP on another core (cfg.dsp_wake): the CPU's periodic sync
 * posts the run up to its clock (dsp_post()) and goes on while the other
 * core runs it (ip12_dsp_work()); every other sync (a CPU access to the
 * DSP's registers or SRAM, a reset) first waits for that run (dsp_join()),
 * then has the other core run the rest while it waits. One side owns the
 * DSP at a time (w_state, released and acquired), and while the other core
 * does, what its side does to the CPU's (the interrupt, translated code a
 * DMA overwrote) waits for the CPU's next join: up to one quantum later
 * than in step. The sound's ring is the one thing both touch at once
 * (audio_in, audio_out). IRIX playing sound (sgi_host, 2026-12-08): 93% of
 * the DSP's time went by the periodic sync, 7% by the CPU's reads of
 * HANDTX and CINTSTAT (~105 a second). The DSP's code on the other core ran
 * at 0.68 instructions a clock against 0.51 on the CPU's (its caches its
 * own) ---- */

enum { W_CPU, W_POSTED, W_DONE };

/* The CPU's clock in DSP clocks (hd.target), the next periodic sync planned */
static uint64_t dsp_target(ip12_t *m)
{
    uint64_t dc = m->cpu.clk - m->hd.cpu_seen;
    m->hd.cpu_seen = m->cpu.clk;
    m->hd.next_sync = m->cpu.clk + (uint64_t)DSP_QUANTUM_US * m->clk_us;
    while (dc) {
        uint32_t c = dc > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)dc;
        uint64_t p = (uint64_t)c * m->hd.ratio + m->hd.frac;
        m->hd.frac = (uint32_t)p;
        m->hd.target += p >> 32;
        dc -= c;
    }
    return m->hd.target;
}

#ifdef DSP56K_PATHSTAT
/* (a measurement build: the host CPU's cycle counter) */
static inline uint32_t ps_cycles(void)
{
#if defined(__riscv)
    uint32_t c;
    __asm__ volatile("csrr %0, cycle" : "=r"(c));
    return c;
#elif defined(__x86_64__) || defined(__i386__)
    return (uint32_t)__builtin_ia32_rdtsc();
#else
    return 0;
#endif
}

/* (... the core running the CPU: its instructions retired and clocks so far, read by the snapshots on the other
 * core; nothing on the host) */
static inline void ps_core_counts(ip12_t *m)
{
#if defined(__riscv)
    uint32_t i, c;
    __asm__ volatile("csrr %0, minstret" : "=r"(i));
    __asm__ volatile("csrr %0, cycle" : "=r"(c));
    m->hd.c1_insns += (uint32_t)(i - m->hd.c1_last[0]);
    m->hd.c1_cycles += (uint32_t)(c - m->hd.c1_last[1]);
    m->hd.c1_last[0] = i;
    m->hd.c1_last[1] = c;
#else
    (void)m;
#endif
}
#endif

/* The DSP the CPU's again: the posted run waited for (`periodic`: by the
 * periodic sync, for the statistics), what it left done */
static void dsp_join_from(ip12_t *m, int periodic)
{
#ifdef DSP56K_PATHSTAT
    ps_core_counts(m);
#endif
    uint32_t st = __atomic_load_n(&m->hd.w_state, __ATOMIC_ACQUIRE);
    if (st == W_CPU) {
        return;
    }
    if (st == W_POSTED) {
#ifdef DSP56K_PATHSTAT
        uint32_t c0 = ps_cycles();
#endif
        uint64_t spins = 0;
        while (__atomic_load_n(&m->hd.w_state, __ATOMIC_ACQUIRE) == W_POSTED) {
            spins++;
        }
        m->hd.joins[periodic ? 0 : 1]++;
        m->hd.spins[periodic ? 0 : 1] += spins;
#ifdef DSP56K_PATHSTAT
        m->hd.wait_clk[periodic ? 0 : 1] += (uint32_t)(ps_cycles() - c0);
#endif
    }
    m->hd.w_state = W_CPU;
    if (m->hd.w_irq) {
        m->hd.w_irq = false;
        hd_cpu_irq(m);
    }
    if (m->hd.w_inval_hi) {
        mips_jit_invalidate(&m->cpu, m->hd.w_inval_lo, m->hd.w_inval_hi - m->hd.w_inval_lo);
        m->hd.w_inval_lo = m->hd.w_inval_hi = 0;
    }
}

static void dsp_join(ip12_t *m)
{
    dsp_join_from(m, 0);
}

/* The DSP run up to the CPU's present */
static void dsp_sync(ip12_t *m)
{
    dsp_join(m);
    uint64_t target = dsp_target(m);
    if (m->cfg.dsp_wake && m->cfg.dsp->clk < target) {
        m->hd.w_target = target;                        /* (the other core runs it: faster there) */
            __atomic_store_n(&m->hd.w_state, W_POSTED, __ATOMIC_RELEASE);
        m->cfg.dsp_wake(m->cfg.ctx);
        dsp_join(m);
    } else {
        dsp_run_to(m, target);
    }
}

/* The periodic sync with cfg.dsp_wake: the run up to the CPU's present
 * posted to the other core */
static void dsp_post(ip12_t *m)
{
    dsp_join_from(m, 1);
    m->hd.w_target = dsp_target(m);
    if (m->cfg.dsp->clk >= m->hd.w_target) {
        return;                                         /* (nothing to run) */
    }
    m->hd.posts++;
    __atomic_store_n(&m->hd.w_state, W_POSTED, __ATOMIC_RELEASE);
    m->cfg.dsp_wake(m->cfg.ctx);
}

bool ip12_dsp_work(ip12_t *m)
{
    if (__atomic_load_n(&m->hd.w_state, __ATOMIC_ACQUIRE) != W_POSTED) {
        return false;
    }
    m->hd.w_running = true;
#if defined(DSP56K_PATHSTAT) && defined(__riscv)
    uint32_t i0, c0;
    __asm__ volatile("csrr %0, minstret" : "=r"(i0));
    __asm__ volatile("csrr %0, cycle" : "=r"(c0));
#endif
    dsp_run_to(m, m->hd.w_target);
#if defined(DSP56K_PATHSTAT) && defined(__riscv)
    uint32_t i1, c1;
    __asm__ volatile("csrr %0, minstret" : "=r"(i1));
    __asm__ volatile("csrr %0, cycle" : "=r"(c1));
    m->hd.w_calls++;
    m->hd.w_clk += (uint32_t)(c1 - c0);
    m->hd.w_insns += (uint32_t)(i1 - i0);
#endif
    m->hd.w_running = false;
    __atomic_store_n(&m->hd.w_state, W_DONE, __ATOMIC_RELEASE);
    return true;
}

void ip12_dsp_quiesce(ip12_t *m)
{
    if (m->cfg.dsp) {
        dsp_join(m);
    }
}

static void dsp_init(ip12_t *m)
{
    dsp56k_t *d = m->cfg.dsp;
    const dsp56k_bus_t bus = { .read = hd_bus_read, .write = hd_bus_write, .port_out = hd_port_out,
                               .port_in = hd_port_in, .ctx = m };
    dsp56k_init(d, &bus);
    dsp56k_set_ops(d, m->cfg.dsp_ops);
    uint32_t *sram = m->cfg.sram;
    for (uint32_t a = 0; a < 0x10000; a += 0x4000) {
        dsp56k_map(d, DSP56K_X, a, 0x4000, sram + ((a ^ 0x4000) & 0x7FFF));
        dsp56k_map(d, DSP56K_P, a, 0x4000, sram + ((a ^ 0x4000) & 0x7FFF));
        dsp56k_map(d, DSP56K_Y, a, 0x4000, sram + (a & 0x7FFF));
    }
    dsp56k_map(d, DSP56K_Y, 0xFF00, 256, NULL);         /* (the SRAM's words below $FFC0 through the bus) */
    dsp56k_code_memory(d, sram, IP12_SRAM_WORDS);       /* (the translator takes hdsp.lod's code there: the CPU's
                                                           and the DMA's writes reported, dsp56k_wrote()) */
    if (m->cfg.dsp_jit && m->cfg.dsp_jit_code &&
        !dsp56k_jit_init(d, m->cfg.dsp_jit, m->cfg.dsp_jit_code, m->cfg.dsp_jit_bytes)) {
        logf_(m, "the DSP's translator didn't start (its interpreter alone)%.0u%.0u", 0, 0);
    }
    m->hd.ratio = (uint32_t)(((uint64_t)IP12_DSP_HZ << 32) / m->info->cpu_hz);
}

/* The interface at a reset: the DSP held (MISCSR 1: ours, the PROM's first
 * write is 9), nothing pending */
static void dsp_reset(ip12_t *m)
{
    if (m->cfg.dsp) {
        dsp_sync(m);
        dsp56k_set_reset(m->cfg.dsp, true, 2);
    }
    memset(m->hd.reg, 0, sizeof(m->hd.reg));
    m->hd.reg[HD_MISCSR] = 1;
    m->hd.cintstat = m->hd.cintmask = 0;
    m->hd.intstat = m->hd.intmask = m->hd.intconf = m->hd.intpol = 0;
    m->hd.dma_busy = false;
    m->hd.pb = 0x7FFF;
    memset(m->hd.chip, 0, sizeof(m->hd.chip));
    hd_rate(m);
}

/* A register from the CPU's side (0x1FB80180 + 4i) */
static uint32_t hd_cpu_read(ip12_t *m, unsigned i)
{
    if (!m->cfg.dsp) {
        return m->hd.reg[i];
    }
    dsp_sync(m);
    switch (i) {
    case HD_COUNTER: return hd_counter(m->cfg.dsp->clk);
    case HD_HANDTX:
        m->hd.intstat |= 0x20;
        hd_irqa(m);
        return m->hd.reg[i];
    case 8: return m->hd.cintstat;
    case 9: return m->hd.cintmask;
    default: return m->hd.reg[i];
    }
}

static void hd_cpu_write(ip12_t *m, unsigned i, uint32_t v, uint32_t pa)
{
    if (!m->cfg.dsp) {
        m->hd.reg[i] = v;
        note(m, DEV_DSP, pa, true);                     /* (no DSP56001 runs behind them) */
        return;
    }
    dsp_sync(m);
    dsp56k_t *d = m->cfg.dsp;
    switch (i) {
    case HD_COUNTER:
        return;
    case 8:
        m->hd.cintstat &= (uint8_t)v;
        hd_cpu_irq(m);
        return;
    case 9:
        m->hd.cintmask = (uint8_t)v;
        hd_cpu_irq(m);
        return;
    case HD_MISCSR: {
        bool was = m->hd.reg[i] & 1;
        m->hd.reg[i] = v & 0xFFFFFFu;
        if ((v & 1) != was) {
            dsp56k_set_reset(d, (v & 1) != 0, 2);       /* (MODB:MODA strapped 10: P:$E000) */
            m->hd.dma_busy = false;
            if (!(v & 1)) {
                logf_(m, "DSP56001 started (MISCSR %X, PC %08X)", (unsigned)v, (unsigned)m->cpu.pc);
                plan_events(m);
                mips_lower_until(&m->cpu, m->next_event);
            }
        }
        return;
    }
    case HD_HANDRX:
        note(m, DEV_DSP_HANDRX, pa, true);
        m->hd.reg[i] = v & 0xFFFFFFu;
        return;
    case HD_DMACTRL:
        m->hd.reg[i] = v & 0xFFFFFFu;
        if (v & 1) {
            m->hd.dma_busy = true;
            m->hd.dma_due = d->clk + DSP_DMA_CLOCKS(m->hd.reg[HD_DMAWDCNT] & 0xFFFF);
        }
        return;
    default:
        m->hd.reg[i] = v & 0xFFFFFFu;
        return;
    }
}

int ip12_audio_read(ip12_t *m, int16_t *dst, int max)
{
    int n = 0;
    if (!m->cfg.audio_buf) {
        return 0;
    }
    uint32_t in = __atomic_load_n(&m->hd.audio_in, __ATOMIC_ACQUIRE);  /* (the DSP may run on another core) */
    while (n < max && m->hd.audio_out != in) {
        const int16_t *p = m->cfg.audio_buf + 2 * (m->hd.audio_out++ & (IP12_AUDIO_FRAMES - 1));
        dst[2 * n] = p[0];
        dst[2 * n + 1] = p[1];
        n++;
    }
    return n;
}

unsigned ip12_audio_rate(const ip12_t *m)
{
    return m->hd.rate;
}

void ip12_audio_render(ip12_t *m, int16_t *dst, int n)
{
    uint32_t in = __atomic_load_n(&m->hd.audio_in, __ATOMIC_ACQUIRE);  /* (the DSP may run on another core) */
    uint32_t have = in - m->hd.audio_out;
    if (!m->cfg.audio_buf || !have || n <= 0) {
        memset(dst, 0, (size_t)n * 4);
        __atomic_store_n(&m->hd.audio_out, in, __ATOMIC_RELEASE);
        return;
    }
    const int16_t *buf = m->cfg.audio_buf;
    uint32_t base = m->hd.audio_out;
    /* (nearest: output frame i takes source frame i * have / n, stepped by
       the quotient and the remainder's carry: a 64-bit division a frame was
       1% of the Tab5's core 1) */
    uint32_t q = have / (uint32_t)n, rem = have % (uint32_t)n, k = 0, r = 0;
    for (int i = 0; i < n; i++) {
        const int16_t *p = buf + 2 * ((base + k) & (IP12_AUDIO_FRAMES - 1));
        dst[2 * i] = p[0];
        dst[2 * i + 1] = p[1];
        k += q;
        r += rem;
        if (r >= (uint32_t)n) {
            r -= (uint32_t)n;
            k++;
        }
    }
    __atomic_store_n(&m->hd.audio_out, in, __ATOMIC_RELEASE);
}

static int hpc_read(ip12_t *m, uint32_t pa, int size, uint32_t *v)
{
    uint32_t off = pa & 0x7FFFF;
    m->cpu.clk += WAIT_HPC;
    if (off < 0x100) {                                  /* the DMA channels' registers */
        if (off >= 0xC0 && off < 0xC4) {
            *v = lanes_get(0x40u | (m->hpc_endian & 0x3F), pa, size);   /* 7:6 revision 1: HPC1.5 */
            return 0;
        }
        *v = lanes_get(off < 0x58 ? enet_read(m, off >> 2) : m->hpc_regs[off >> 2], pa, size);
        return 0;
    }
    if (off < 0x120) {                                  /* the Seeq 8003: register n at 0x100 + 4n */
        uint8_t b = seeq8003_read(&m->seeq, (int)((off >> 2) & 7));
        enet_irq(m);
        *v = byte_lanes(b, size);
        return 0;
    }
    if (off >= 0x120 && off < 0x128) {                  /* the WD33C93A: A0 = address bit 2 */
        uint8_t b = wd33c93_read(&m->scsi, (off >> 2) & 1, m->cpu.clk);
        soon(m);
        *v = byte_lanes(b, size);
        return 0;
    }
    if (off >= 0x130 && off < 0x140) {                  /* the parallel port's external registers: latches */
        note(m, DEV_LPT, pa, false);
        *v = byte_lanes(m->lpt[off & 15], size);
        return 0;
    }
    if (off < 0x180) {
        note(m, DEV_HPC, pa, false);
        return 1;
    }
    if (off < 0x1BC) {                                  /* the DSP interface's registers */
        *v = lanes_get(hd_cpu_read(m, (off - 0x180) >> 2), pa, size);
        return 0;
    }
    if (off >= 0x1BC && off < 0x1C0) {
        *v = byte_lanes(aux_read(m), size);
        return 0;
    }
    if (off >= 0x1C0 && off < 0x200) {
        bool absent = false;
        uint8_t b = int2_read(m, (int)((off >> 2) & 15), pa, &absent);
        *v = byte_lanes(b, size);
        return absent;
    }
    if (off >= 0xD00 && off < 0xD20) {
        uint8_t b = escc_read(&m->scc[(off >> 4) & 1], (off & 8) ? Z8530_A : Z8530_B, (off & 4) != 0, m->cpu.clk);
        scc_after(m);
        soon(m);
        *v = byte_lanes(b, size);
        return 0;
    }
    if (off >= 0xD20 && off < 0xD30) {                  /* (no chip: the PBUS's fixed cycle, all ones: ours) */
        note(m, DEV_SCC2, pa, false);
        *v = mask_of(size);
        return 0;
    }
    if (off >= 0xD30 && off < 0xD40) {                  /* the MDACs: their latches (ours: readable) */
        *v = byte_lanes(m->mdac[(off >> 2) & 3], size);
        return 0;
    }
    if (off >= 0xE00 && off < 0xE80) {
        *v = byte_lanes(dp8573_read(&m->rtc, (int)((off >> 2) & 31), m->cpu.clk), size);
        return 0;
    }
    if (off >= 0x50000 && off < 0x50004) {              /* 0x1FBD0000: the board revision */
        *v = lanes_get(BOARD_REV, pa, size);
        return 0;
    }
    if (off >= 0x60000) {                               /* 0x1FBE0000: the DSP's SRAM, 24 bits a word */
        if (m->cfg.dsp) {
            dsp_sync(m);
        }
        *v = lanes_get(m->cfg.sram[(off >> 2) & (IP12_SRAM_WORDS - 1)], pa, size);  /* (bits 31:24 read 0: ours) */
        return 0;
    }
    note(m, off < 0x1000 ? DEV_HPC : DEV_PBUS, pa, false);
    return 1;
}

static void hpc_write(ip12_t *m, uint32_t pa, int size, uint32_t v)
{
    uint32_t off = pa & 0x7FFFF;
    if (off < 0x100) {
        if (off >= 0xC0 && off < 0xC4) {
            m->hpc_endian = v;
            return;
        }
        uint32_t *r = &m->hpc_regs[off >> 2];
        uint32_t nv = size == 4 ? v : lanes_put(*r, pa, size, v);
        if (off >= 0x88 && off < 0x98) {                /* the SCSI channel */
            scsi_dma_write(m, off >> 2, nv);
            soon(m);
            return;
        }
        if (off < 0x58) {                               /* the Ethernet channels */
            enet_write(m, off >> 2, nv);
            return;
        }
        *r = nv;
        if ((off & ~3u) == 0xB4 && (*r & 0x80)) {       /* the parallel port's channel started: nothing moves */
            note(m, DEV_DMA, pa, true);
        }
        return;
    }
    if (off < 0x120) {
        seeq8003_write(&m->seeq, (int)((off >> 2) & 7), (uint8_t)v);
        return;
    }
    if (off >= 0x120 && off < 0x128) {
        wd33c93_write(&m->scsi, (off >> 2) & 1, (uint8_t)v, m->cpu.clk);
        soon(m);
        return;
    }
    if (off >= 0x130 && off < 0x140) {
        note(m, DEV_LPT, pa, true);
        m->lpt[off & 15] = (uint8_t)v;
        return;
    }
    if (off < 0x180) {
        write_error(m, DEV_HPC, pa);
        return;
    }
    if (off < 0x1BC) {
        unsigned i = (off - 0x180) >> 2;
        hd_cpu_write(m, i, size == 4 ? v : lanes_put(m->hd.reg[i], pa, size, v), pa);
        return;
    }
    if (off >= 0x1BC && off < 0x1C0) {
        aux_write(m, (uint8_t)v);
        return;
    }
    if (off >= 0x1C0 && off < 0x200) {
        int2_write(m, (int)((off >> 2) & 15), pa, (uint8_t)v);
        return;
    }
    if (off >= 0xD00 && off < 0xD20) {
        escc_write(&m->scc[(off >> 4) & 1], (off & 8) ? Z8530_A : Z8530_B, (off & 4) != 0, (uint8_t)v, m->cpu.clk);
        scc_after(m);
        soon(m);
        return;
    }
    if (off >= 0xD20 && off < 0xD30) {
        note(m, DEV_SCC2, pa, true);                    /* (no chip: the write goes nowhere) */
        return;
    }
    if (off >= 0xD30 && off < 0xD40) {
        m->mdac[(off >> 2) & 3] = (uint8_t)v;
        return;
    }
    if (off >= 0xE00 && off < 0xE80) {
        dp8573_write(&m->rtc, (int)((off >> 2) & 31), (uint8_t)v, m->cpu.clk);
        return;
    }
    if (off >= 0x50000 && off < 0x50004) {
        return;                                         /* (the board revision: read only) */
    }
    if (off >= 0x60000) {
        if (m->cfg.dsp) {
            dsp_sync(m);
        }
        uint32_t *r = &m->cfg.sram[(off >> 2) & (IP12_SRAM_WORDS - 1)];
        *r = (size == 4 ? v : lanes_put(*r, pa, size, v)) & 0x00FFFFFFu;
        if (m->cfg.dsp) {
            dsp56k_wrote(m->cfg.dsp, r, 1);
        }
        return;
    }
    write_error(m, off < 0x1000 ? DEV_HPC : DEV_PBUS, pa);
}

/* ---- Physical space ---- */

static int io_read(ip12_t *m, uint32_t pa, int size, uint32_t *v)
{
    int e;
    if (pa >= 0x1FA00000u && pa < 0x1FB00000u) {
#ifdef MIPS_III
        if (m->cpu.model.mips3) {
            uint32_t off = pa - 0x1FA00000u;
            /* RPSS is free-running. MC bank registers are paired halves. */
            uint32_t word = off / 8 == 0x1000 / 8 ? (uint32_t)(m->cpu.clk / 10) :
                            off < sizeof(m->mc) * 2 ? m->mc[off >> 3] : 0;
            *v = lanes_get(word, pa, size);
            return 0;
        }
#endif
        e = pic_read(m, pa, size, v);
    } else if (pa >= 0x1FB80000u && pa < 0x1FC00000u) {
        e = hpc_read(m, pa, size, v);
    } else if (pa >= 0x1FC00000u && pa < 0x20000000u) {
        note(m, DEV_PROM_HIGH, pa, false);
        e = 1;
    } else if (pa < 0x10000000u) {
        note(m, DEV_LOCAL, pa, false);
        e = 1;
    } else if (pa < 0x1F000000u || pa >= 0x20000000u) {
        note(m, pa < 0x20000000u ? DEV_VME : DEV_HIGH, pa, false);
        e = 1;
    } else if (pa >= 0x1F3F0000u && pa < 0x1F3F8000u && m->cfg.gfx) {
        m->cpu.clk += WAIT_GFX;
        *v = lg1_read(m->cfg.gfx, pa & 0x7FFF, size);
        e = 0;
    } else if (pa < 0x1F400000u) {
        /* no graphics board: the PROM probes LG1's heads unguarded (its
           exception handler panics), so an empty graphics slot can't time
           out; it reads all ones here (ours) */
        note(m, DEV_GFX, pa, false);
        *v = mask_of(size);
        e = 0;
    } else if (pa < 0x1F800000u) {
        note(m, DEV_GIO, pa, false);
        e = 1;
    } else {
        note(m, DEV_GIO_HPC, pa, false);
        e = 1;
    }
    if (!e) {
        io_trace(m, false, pa, size, *v);
    } else if (m->io_trace_hi && pa >= m->io_trace_lo && pa <= m->io_trace_hi && m->cfg.log) {
        logf_(m, "io R %08X bus error (PC %08X)", (unsigned)pa, (unsigned)m->cpu.pc);
    }
    return e;
}

static void io_write(ip12_t *m, uint32_t pa, int size, uint32_t v)
{
    io_trace(m, true, pa, size, v);
    if (pa >= 0x1FA00000u && pa < 0x1FB00000u) {
#ifdef MIPS_III
        if (m->cpu.model.mips3) {
            unsigned reg = (pa - 0x1FA00000u) >> 3;
            if (reg < sizeof(m->mc) / sizeof(m->mc[0])) {
                m->mc[reg] = lanes_put(m->mc[reg], pa, size, v);
                if (reg == 0xC0 / 8 || reg == 0xC8 / 8) {
                    m->memcfg[reg - 0xC0 / 8] = m->mc[reg];
                    map_memory(m);
                }
            }
            return;
        }
#endif
        pic_write(m, pa, size, v);
    } else if (pa >= 0x1FB80000u && pa < 0x1FC00000u) {
        hpc_write(m, pa, size, v);
    } else if (pa >= 0x1FC00000u && pa < 0x1FC00000u + m->info->prom_bytes) {
        /* (the EPROM: writes go nowhere) */
    } else if (pa >= 0x1FC00000u && pa < 0x20000000u) {
        write_error(m, DEV_PROM_HIGH, pa);
    } else if (pa < 0x10000000u) {
        write_error(m, DEV_LOCAL, pa);
    } else if (pa < 0x1F000000u || pa >= 0x20000000u) {
        write_error(m, pa < 0x20000000u ? DEV_VME : DEV_HIGH, pa);
    } else if (pa >= 0x1F3F0000u && pa < 0x1F3F8000u && m->cfg.gfx) {
        lg1_write(m->cfg.gfx, pa & 0x7FFF, size, v);
    } else if (pa < 0x1F400000u) {
        note(m, DEV_GFX, pa, true);                     /* (no graphics board: the write goes nowhere) */
    } else if (pa < 0x1F800000u) {
        write_error(m, DEV_GIO, pa);
    } else {
        write_error(m, DEV_GIO_HPC, pa);
    }
}

/* ---- The CPU's bus ---- */

/* IP20 aliases the low 512 KB of RAM at physical zero for vectors. */
static inline uint32_t ram_alias(const ip12_t *m, uint32_t pa)
{
    return m->cpu.model.mips3 && pa < 0x80000u ? pa + 0x08000000u : pa;
}

static int bus_read(void *ctx, uint32_t pa, int size, uint32_t *v)
{
    ip12_t *m = ctx;
    pa = ram_alias(m, pa);
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        if (p) {
            m->cpu.clk += WAIT_RAM;
            *v = ram_get(p, pa & 0x3FFFFF, size);
            return 0;
        }
        if (m->unit_kind[pa >> 22] == IP12_UNIT_EMPTY) {
            m->cpu.clk += WAIT_RAM;
            *v = lanes_get(m->floating, pa, size);
            return 0;
        }
    } else if (pa - 0x1FC00000u < m->info->prom_bytes) {
        m->cpu.clk += WAIT_PROM;
        *v = be_get(m->cfg.prom + (pa - 0x1FC00000u), size);
        return 0;
    }
    return io_read(m, pa, size, v);
}

static int bus_fetch(void *ctx, uint32_t pa, uint32_t *insn)
{
    ip12_t *m = ctx;
    pa = ram_alias(m, pa);
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        if (p) {
            m->cpu.clk += WAIT_RAM;
            *insn = ram_get(p, pa & 0x3FFFFC, 4);
            return 0;
        }
    } else if (pa - 0x1FC00000u < m->info->prom_bytes) {
        m->cpu.clk += WAIT_PROM;
        *insn = be_get(m->cfg.prom + (pa - 0x1FC00000u), 4);
        return 0;
    }
    return bus_read(ctx, pa, 4, insn);
}

static void bus_write(void *ctx, uint32_t pa, int size, uint32_t v)
{
    ip12_t *m = ctx;
    pa = ram_alias(m, pa);
    if (pa < 0x10000000u) {
        uint8_t *p = m->unit[pa >> 22];
        if (p) {
            ram_put(p, pa & 0x3FFFFF, size, v);
            m->floating = lanes_put(m->floating, pa, size, v);
            return;
        }
        if (m->unit_kind[pa >> 22] == IP12_UNIT_EMPTY) {
            m->floating = lanes_put(m->floating, pa, size, v);
            return;
        }
    }
    io_write(m, pa, size, v);
}

/* Plain memory without side effects (the wait-loop skip): RAM and the PROM */
static int bus_peek(void *ctx, uint32_t pa, uint32_t *word)
{
    ip12_t *m = ctx;
    pa = ram_alias(m, pa);
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        if (p) {
            *word = ram_get(p, pa & 0x3FFFFCu, 4);
            return 0;
        }
    } else if (pa - 0x1FC00000u < m->info->prom_bytes) {
        *word = be_get(m->cfg.prom + ((pa - 0x1FC00000u) & ~3u), 4);
        return 0;
    }
    return 1;
}

/* ---- The machine ---- */

static const mips_model_t s_cpu = {
    .prid = 0x0230,                                     /* the R3000A ("Revision 3.0") */
    .icache_kb = 32, .dcache_kb = 32,
    .iblock = IBLOCK, .dblock = DBLOCK,
    .fpu = true, .fcr0 = 0x0340,                        /* the R3010A ("Revision 4.0") */
    .fpu_irq = 0,
};

uint32_t ip12_cache_bytes(void)
{
    return mips_cache_bytes(&s_cpu);
}

uint32_t ip12_icache_bytes(void)
{
    return mips_icache_bytes(&s_cpu);
}

uint32_t ip12_dcache_bytes(void)
{
    return mips_dcache_bytes(&s_cpu);
}

uint8_t ip12_nvram_checksum(const uint16_t nvram[IP12_NVRAM_WORDS])
{
    uint8_t c = 0xA5;
    for (int i = 0; i < 64; i++) {
        uint8_t hi = (uint8_t)(nvram[i] >> 8), lo = (uint8_t)nvram[i];
        c ^= i == 24 ? hi : (uint8_t)(hi ^ lo);
        c = (uint8_t)(c << 1 | c >> 7);
    }
    return c;
}

/* The layout (NetBSD's arcemu.c): bootmode 0, state 1 ('V': valid), netaddr
 * 2, lbaud 18, rbaud 23, console 28, the colours 29-46, keydb 47, the pad 48,
 * the checksum 49, diskless 50, nokbd 51, bootfile 52, passwd 102, volume
 * 119, the Ethernet address 122. The values are the PROM's own defaults,
 * read from what it writes over a bad NVRAM, but the console ('d': serial)
 */
void ip12_nvram_new(uint16_t nvram[IP12_NVRAM_WORDS], const uint8_t ether[6])
{
    uint8_t b[2 * IP12_NVRAM_WORDS];
    memset(b, 0, 128);
    memset(b + 128, 0xFF, sizeof(b) - 128);
    b[0] = 'c';
    b[1] = 'V';
    memcpy(b + 2, "192.0.2.1", 9);
    memcpy(b + 18, "9600", 4);
    memcpy(b + 23, "1200", 4);
    b[28] = 'd';
    b[47] = 'd';
    b[48] = 0xFF;
    b[50] = '0';
    memcpy(b + 52, "dksc(0,1,8)sash", 15);
    memcpy(b + 119, "128", 3);
    memcpy(b + 122, ether, 6);
    for (int i = 0; i < IP12_NVRAM_WORDS; i++) {
        nvram[i] = (uint16_t)(b[2 * i] << 8 | b[2 * i + 1]);
    }
    nvram[24] = (uint16_t)((nvram[24] & 0xFF00) | ip12_nvram_checksum(nvram));
}

bool ip12_memory_banks(unsigned mb, uint8_t bank_mb[IP12_BANKS])
{
    memset(bank_mb, 0, IP12_BANKS);
    /* the larger SIMMs first; one bank of 4 MB SIMMs at most */
    static const struct { uint16_t mb; uint8_t banks[3]; } s_sets[] = {
        { 8, { 8 } }, { 16, { 8, 8 } }, { 24, { 8, 8, 8 } }, { 32, { 32 } }, { 40, { 32, 8 } },
        { 48, { 32, 16 } }, { 56, { 32, 16, 8 } }, { 64, { 32, 32 } }, { 72, { 32, 32, 8 } },
        { 80, { 32, 32, 16 } }, { 96, { 32, 32, 32 } },
    };
    for (size_t i = 0; i < sizeof(s_sets) / sizeof(s_sets[0]); i++) {
        if (s_sets[i].mb == mb) {
            memcpy(bank_mb, s_sets[i].banks, 3);
            return true;
        }
    }
    return false;
}

void ip12_init(ip12_t *m, const ip12_config_t *cfg)
{
    memset(m, 0, sizeof(*m));
    m->cfg = *cfg;
    const mips_model_t *cpu = &s_cpu;
#ifdef MIPS_III
    static const mips_model_t r4000 = {
        .prid = 0x0430, .fpu = true, .fcr0 = 0x0500, .mips3 = true,
        .icache_kb = 8, .dcache_kb = 8, .iblock = 4, .dblock = 4,
        .config = 0x00000240u,          /* 8 KB primary I/D, SysAD clock /2 (50 MHz bus / 100 MHz CPU) */
    };
    if (cfg->model == SGI_INDIGO_R4000) cpu = &r4000;
    m->info = sgi_model_info(cfg->model);
#else
    m->info = sgi_model_info(SGI_INDIGO_R3000);
#endif
    m->clk_us = m->info->cpu_hz / 1000000;
    /* (RAM for the translator's stores, D-cache refills and uncached loads:
       bus_write()'s units, no wait states, the memory bus's last word kept;
       bus_read()'s WAIT_RAM a read) */
    const mips_bus_t bus = { .ctx = m, .fetch = bus_fetch, .read = bus_read, .write = bus_write, .peek = bus_peek,
                             .ram = m->unit, .ram_units = 64, .ram_shift = 22, .ram_last = &m->floating,
                             .ram_read_wait = WAIT_RAM };
    if (cfg->dcache_mem) {
        mips_init_split(&m->cpu, cpu, &bus, cfg->cache_mem, cfg->dcache_mem);
    } else {
        mips_init(&m->cpu, cpu, &bus, cfg->cache_mem);
    }
    /* IRIX's idle loop passes without the CPU (mips.h: the devices run
       between slices, so nothing it reads changes inside one) */
    m->cpu.wait_skip = !cpu->mips3;
    /* the 8254: counter 2 from a 1 MHz clock, its OUT clocking counters 0 and 1 */
    const pit8254_clock_t clocks[3] = {
        { .src = 2 }, { .src = 2 }, { .src = PIT8254_STEADY, .period = m->clk_us },
    };
    pit8254_init(&m->pit, clocks);
    /* the SCCs: PCLK 10 MHz, RTxC 3.6864 MHz (docs/hardware.md: 9600 baud is
       an exact time constant from it) */
    z8530_config_t scc = { .pclk = 10000000, .rtxc = 3686400, .time_hz = m->info->cpu_hz, .ctx = m,
                           .tx = scc0_tx, .irq = scc0_irq };
    escc_init(&m->scc[0], &scc);
    scc.tx = scc1_tx;
    escc_init(&m->scc[1], &scc);
    sgikbd_init(&m->kbd, 0);                            /* (DIP switch 0: the US layout, ours) */
    sgims_init(&m->mouse);
    wd33c93_config_t scsi = { .clock_hz = SCSI_HZ, .time_hz = m->info->cpu_hz, .ctx = m, .irq = scsi_irq,
                              .dma = scsi_dma, .trace_cdb = scsi_trace_cdb, .trace_int = scsi_trace_int };
    memcpy(scsi.bus, cfg->scsi, sizeof(scsi.bus));
    wd33c93_init(&m->scsi, &scsi);
    dp8573_init(&m->rtc, m->info->cpu_hz, cfg->time_now ? cfg->time_now(cfg->ctx) : -1, RTC_YEAR_BASE, 0);
    eeprom93cs56_init(&m->eeprom, cfg->nvram, (uint64_t)EEPROM_WRITE_US * m->clk_us);
    if (cfg->dsp) {
        dsp_init(m);
    }
    ip12_reset(m, IP12_RESET_POWER);
}

void ip12_reset(ip12_t *m, ip12_reset_t kind)
{
    if (m->cfg.dsp) {
        dsp_join(m);                                    /* (the DSP's posted run done first) */
    }
    if (kind != IP12_RESET_POWER) {
        uint64_t n = m->resets;
        if (n <= 8 || !(n & (n - 1))) {                 /* (the first eight, then powers of two) */
            logf_(m, "reset %u: the PIC's SYSRESET at PC %08X", (unsigned)n, (unsigned)m->cpu.pc);
        }
    }
    /* the PIC: big endian, no memory (the PROM sizes the banks) */
    m->cpuctrl = 0x0002;
    m->sysid = PIC_SYSID;
    m->memcfg[0] = m->memcfg[1] = 0x003F003Fu;
#ifdef MIPS_III
    if (m->cpu.model.mips3) {
        memset(m->mc, 0, sizeof(m->mc));
        m->memcfg[0] = m->memcfg[1] = 0;
    }
#endif
    m->parity = m->cpu_paraddr = m->dma_paraddr = 0;
    m->bus_error = false;
    m->reset_pending = false;
    map_memory(m);
    /* INT2: masks clear, timers unlatched */
    m->local0_mask = m->local1_mask = m->map_mask0 = m->map_mask1 = m->int2_config = 0;
    m->timer[0] = m->timer[1] = false;
    for (int i = 0; i < 2; i++) {
        m->timer_seen[i] = pit8254_rises(&m->pit, i, m->cpu.clk);
    }
    /* HPC1.5 */
    m->hpc_endian = 0;
    memset(m->hpc_regs, 0, sizeof(m->hpc_regs));
    aux_write(m, 0);
    seeq8003_reset(&m->seeq);
    m->enet_pending = false;
    m->enet_tx_status = m->enet_rx_status = 0;
    m->enet_frame = 0;
    escc_reset(&m->scc[0], m->cpu.clk);
    escc_reset(&m->scc[1], m->cpu.clk);
    m->vr_pending = false;
    if (m->cfg.gfx) {
        lg1_reset(m->cfg.gfx);                          /* (the board's reset line: ours) */
        m->next_vblank = m->cpu.clk + m->info->cpu_hz / 60;
    }
    m->local0 = m->local1 = 0;
    dsp_reset(m);
    memset(m->mdac, 0, sizeof(m->mdac));
    memset(m->lpt, 0, sizeof(m->lpt));
    if (kind == IP12_RESET_POWER) {
        memset(m->cfg.sram, 0, IP12_SRAM_WORDS * sizeof(uint32_t));
        if (m->cfg.dsp) {
            dsp56k_wrote(m->cfg.dsp, m->cfg.sram, IP12_SRAM_WORDS);
        }
    }
    scc_irq(m);
    wd33c93_reset(&m->scsi, m->cpu.clk);               /* (the board's reset reaches its MR-) */
    mips_reset(&m->cpu);
    m->cpu.clk += 16;                                   /* (a reset takes time: never none) */
    m->resets++;
    update_irq(m);
    plan_events(m);
}

void ip12_run(ip12_t *m, uint64_t until)
{
    while (m->cpu.clk < until) {
        mips_run(&m->cpu, until < m->next_event ? until : m->next_event);
        if (m->reset_pending) {
            ip12_reset(m, IP12_RESET_SYSRESET);
        }
        events(m);
        if (m->stop) {
            m->stop = false;
            return;
        }
    }
}

bool ip12_nvram_changed(ip12_t *m)
{
    bool c = m->eeprom.changed;
    m->eeprom.changed = false;
    return c;
}

int ip12_peek_phys(const ip12_t *m, uint32_t pa)
{
    pa = ram_alias(m, pa);
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        return p ? p[(pa & 0x3FFFFF) ^ 3] : -1;
    }
    if (pa - 0x1FC00000u < m->info->prom_bytes) {
        return m->cfg.prom[pa - 0x1FC00000u];
    }
    return -1;
}

int ip12_peek(const ip12_t *m, uint32_t va)
{
    if (va >= 0x80000000u && va < 0xC0000000u) {
        return ip12_peek_phys(m, va & 0x1FFFFFFFu);
    }
    uint32_t v;
    if (mips_peek_load(&m->cpu, va, 1, &v)) {
        return (int)(v & 0xFF);
    }
    return -1;
}

void ip12_poke(ip12_t *m, uint32_t va, uint8_t v)
{
    uint32_t pa;
    if (va >= 0x80000000u && va < 0xC0000000u) {
        pa = va & 0x1FFFFFFFu;
    } else {
        return;
    }
    pa = ram_alias(m, pa);
    if (pa < 0x10000000u) {
        uint8_t *p = m->unit[pa >> 22];
        if (p) {
            p[(pa & 0x3FFFFF) ^ 3] = v;
        }
    }
}
