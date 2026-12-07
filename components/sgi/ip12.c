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
    DEV_SCSI_DMA_NOWHERE, DEV_SCSI_DMA_DIR, DEV_LPT, DEV_GDMA,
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
    mips_set_irq(&m->cpu, lines);
}

/* ---- Time and events: the SCCs' characters, the timers' edges ---- */

static inline uint64_t now_us(const ip12_t *m)
{
    return m->cpu.clk / m->clk_us;
}

static void scc_after(ip12_t *m);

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
    sgikbd_sync(&m->kbd, now_us(m));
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
        if (base == 0x3F) {
            continue;
        }
        for (uint32_t i = 0; i < units && base + i < 64; i++) {
            uint32_t u = base + i;
            if (m->cfg.bank_mb[b] && m->cfg.bank_ram[b]) {
                uint32_t size = (uint32_t)m->cfg.bank_mb[b] << 20;
                m->unit[u] = m->cfg.bank_ram[b] + ((i << 22) & (size - 1));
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
static void dma_copy(ip12_t *m, uint32_t pa, uint8_t *buf, uint32_t n, bool to_memory)
{
    while (n) {
        uint32_t off = pa & 0x3FFFFF, k = 0x400000 - off;
        k = k < n ? k : n;
        uint8_t *p = pa < 0x10000000u ? m->unit[pa >> 22] : NULL;
        if (p) {
            if (to_memory) {
                memcpy(p + off, buf, k);
                mips_jit_invalidate(&m->cpu, pa, k);    /* (translated code there goes) */
            } else {
                memcpy(buf, p + off, k);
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
    if (off < 0x1BC) {                                  /* the DSP interface's registers: kept */
        *v = lanes_get(m->hpc_dsp[(off - 0x180) >> 2], pa, size);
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
        uint32_t *r = &m->hpc_dsp[(off - 0x180) >> 2];
        *r = size == 4 ? v : lanes_put(*r, pa, size, v);
        note(m, DEV_DSP, pa, true);                     /* (no DSP56001 runs behind them) */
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
        uint32_t *r = &m->cfg.sram[(off >> 2) & (IP12_SRAM_WORDS - 1)];
        *r = (size == 4 ? v : lanes_put(*r, pa, size, v)) & 0x00FFFFFFu;
        return;
    }
    write_error(m, off < 0x1000 ? DEV_HPC : DEV_PBUS, pa);
}

/* ---- Physical space ---- */

static int io_read(ip12_t *m, uint32_t pa, int size, uint32_t *v)
{
    int e;
    if (pa >= 0x1FA00000u && pa < 0x1FB00000u) {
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
        pic_write(m, pa, size, v);
    } else if (pa >= 0x1FB80000u && pa < 0x1FC00000u) {
        hpc_write(m, pa, size, v);
    } else if (pa >= 0x1FC00000u && pa < 0x1FC40000u) {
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

static int bus_read(void *ctx, uint32_t pa, int size, uint32_t *v)
{
    ip12_t *m = ctx;
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        if (p) {
            m->cpu.clk += WAIT_RAM;
            *v = be_get(p + (pa & 0x3FFFFF), size);
            return 0;
        }
        if (m->unit_kind[pa >> 22] == IP12_UNIT_EMPTY) {
            m->cpu.clk += WAIT_RAM;
            *v = lanes_get(m->floating, pa, size);
            return 0;
        }
    } else if (pa - 0x1FC00000u < IP12_PROM_BYTES) {
        m->cpu.clk += WAIT_PROM;
        *v = be_get(m->cfg.prom + (pa - 0x1FC00000u), size);
        return 0;
    }
    return io_read(m, pa, size, v);
}

static int bus_fetch(void *ctx, uint32_t pa, uint32_t *insn)
{
    ip12_t *m = ctx;
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        if (p) {
            m->cpu.clk += WAIT_RAM;
            *insn = be_get(p + (pa & 0x3FFFFF), 4);
            return 0;
        }
    } else if (pa - 0x1FC00000u < IP12_PROM_BYTES) {
        m->cpu.clk += WAIT_PROM;
        *insn = be_get(m->cfg.prom + (pa - 0x1FC00000u), 4);
        return 0;
    }
    return bus_read(ctx, pa, 4, insn);
}

static void bus_write(void *ctx, uint32_t pa, int size, uint32_t v)
{
    ip12_t *m = ctx;
    if (pa < 0x10000000u) {
        uint8_t *p = m->unit[pa >> 22];
        if (p) {
            be_put(p + (pa & 0x3FFFFF), size, v);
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
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        if (p) {
            *word = be_get(p + (pa & 0x3FFFFCu), 4);
            return 0;
        }
    } else if (pa - 0x1FC00000u < IP12_PROM_BYTES) {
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
    m->info = sgi_model_info(SGI_INDIGO_R3000);
    m->clk_us = m->info->cpu_hz / 1000000;
    /* (RAM for the translator's stores: bus_write()'s units, no wait states,
       the memory bus's last word kept) */
    const mips_bus_t bus = { .ctx = m, .fetch = bus_fetch, .read = bus_read, .write = bus_write, .peek = bus_peek,
                             .ram = m->unit, .ram_units = 64, .ram_shift = 22, .ram_last = &m->floating };
    if (cfg->dcache_mem) {
        mips_init_split(&m->cpu, &s_cpu, &bus, cfg->cache_mem, cfg->dcache_mem);
    } else {
        mips_init(&m->cpu, &s_cpu, &bus, cfg->cache_mem);
    }
    /* IRIX's idle loop passes without the CPU (mips.h: the devices run
       between slices, so nothing it reads changes inside one) */
    m->cpu.wait_skip = true;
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
    ip12_reset(m, IP12_RESET_POWER);
}

void ip12_reset(ip12_t *m, ip12_reset_t kind)
{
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
    memset(m->hpc_dsp, 0, sizeof(m->hpc_dsp));
    memset(m->mdac, 0, sizeof(m->mdac));
    memset(m->lpt, 0, sizeof(m->lpt));
    if (kind == IP12_RESET_POWER) {
        memset(m->cfg.sram, 0, IP12_SRAM_WORDS * sizeof(uint32_t));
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
    if (pa < 0x10000000u) {
        const uint8_t *p = m->unit[pa >> 22];
        return p ? p[pa & 0x3FFFFF] : -1;
    }
    if (pa - 0x1FC00000u < IP12_PROM_BYTES) {
        return m->cfg.prom[pa - 0x1FC00000u];
    }
    return -1;
}

int ip12_peek(const ip12_t *m, uint32_t va)
{
    if (va >= 0x80000000u && va < 0xC0000000u) {
        return ip12_peek_phys(m, va & 0x1FFFFFFFu);
    }
    return -1;
}
