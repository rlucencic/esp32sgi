/*
 * SGI Indy (IP24 / IP22) workstation board emulation.
 *
 * Implements the MC memory controller, HPC3 peripheral controller (SCSI0 DMA,
 * Ethernet DMA, 93CS56 EEPROM, DS1286 RTC, HAL2 audio registers), IOC2
 * (Z85230 ESCC, 8042 PS/2 keyboard & mouse, INT3, 8254 PIT), and Newport XL24
 * graphics at GIO64 slot 0 (0x1F0F0000).
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "ip22.h"

#ifdef MIPS_III

#define WAIT_RAM        4
#define WAIT_PROM       16
#define WAIT_IO         10
#define WAIT_GFX        6
#define SCSI_HZ         10000000u
#define EEPROM_WRITE_US 10000u

/* INT3 Local 0 bits */
#define L0_FIFO         (1u << 0)
#define L0_SCSI0        (1u << 1)
#define L0_SCSI1        (1u << 2)
#define L0_ENET         (1u << 3)
#define L0_GDMA         (1u << 4)
#define L0_DUART        (1u << 5)
#define L0_GIO1         (1u << 6)
#define L0_VME0         (1u << 7)

/* INT3 Local 1 bits */
#define L1_VBLANK       (1u << 3)
#define L1_PBUS_DMA     (1u << 4)
#define L1_KBD_MOUSE    (1u << 6)
#define L1_RETRACE      (1u << 7)

enum { IP22_UNIT_NONE, IP22_UNIT_RAM, IP22_UNIT_EMPTY };

static const mips_model_t s_r4600 = {
    .prid = 0x2011,                 /* R4600 rev 1.1 */
    .fpu = true,
    .fcr0 = 0x0500,
    .mips3 = true,
    .icache_kb = 16,
    .dcache_kb = 16,
    .iblock = 8,                    /* 32-byte primary cache lines */
    .dblock = 8,
    .config = 0x00000490u,          /* 16 KB I/D, 32B lines, SysAD /2 */
};

static void logf_(ip22_t *m, const char *fmt, ...)
{
    if (!m->cfg.log) {
        return;
    }
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    m->cfg.log(m->cfg.ctx, buf);
}

static inline uint32_t be_get(const uint8_t *p, int size)
{
    if (size == 1) return p[0];
    if (size == 2) return (uint32_t)p[0] << 8 | p[1];
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Host-order 32-bit word RAM (byte at pa sits at pa ^ 3), matching ip12.c */
static inline uint32_t ram_get(const uint8_t *unit, uint32_t off, int size)
{
    if (size == 4) {
        uint32_t w;
        memcpy(&w, unit + off, 4);
        return w;
    }
    if (size == 1) {
        return unit[off ^ 3];
    }
    return (uint32_t)unit[off ^ 3] << 8 | unit[(off + 1) ^ 3];
}

static inline void ram_put(uint8_t *unit, uint32_t off, int size, uint32_t v)
{
    if (size == 4) {
        memcpy(unit + off, &v, 4);
    } else if (size == 1) {
        unit[off ^ 3] = (uint8_t)v;
    } else {
        unit[off ^ 3] = (uint8_t)(v >> 8);
        unit[(off + 1) ^ 3] = (uint8_t)v;
    }
}

static inline uint32_t lanes_get(uint32_t word, uint32_t pa, int size)
{
    if (size == 4) return word;
    int shift = (int)((4 - size - (pa & 3)) * 8);
    return (word >> shift) & (size == 1 ? 0xFFu : 0xFFFFu);
}

static inline uint32_t lanes_put(uint32_t word, uint32_t pa, int size, uint32_t v)
{
    if (size == 4) return v;
    int shift = (int)((4 - size - (pa & 3)) * 8);
    uint32_t mask = (size == 1 ? 0xFFu : 0xFFFFu) << shift;
    return (word & ~mask) | ((v << shift) & mask);
}

/* ---- MC DRAM bank mapping (0x08000000..0x17FFFFFF) ---- */

static void map_memory(ip22_t *m)
{
    for (int i = 0; i < 256; i++) {
        m->unit[i] = NULL;
        m->unit_kind[i] = IP22_UNIT_NONE;
    }
    /* IP24/IP22 MC MEMCFG0 (banks 0,1) and MEMCFG1 (banks 2,3):
     * Each 16-bit halfword: bits 0..7 = base (16 MB units -> << 24, i.e. * 4 in 4 MB units),
     * bits 8..12 = (size_in_4MB - 1), bit 13 = valid, bit 14 = dual-rank. */
    for (int b = IP22_BANKS - 1; b >= 0; b--) {
        uint16_t cfg = (uint16_t)(m->memcfg[b >> 1] >> ((b & 1) ? 0 : 16));
        if (!(cfg & 0x2000u)) {
            continue;
        }
        unsigned base_u = (cfg & 0xFFu) * 4u;
        unsigned units = (((cfg >> 8) & 0x1Fu) + 1u) * 4u;
        uint8_t *ram = m->cfg.bank_ram[b];
        uint32_t size = (uint32_t)m->cfg.bank_mb[b] << 20;
        for (unsigned u = 0; u < units; u++) {
            unsigned idx = base_u + u;
            if (idx >= 256) {
                continue;
            }
            if (ram && size) {
                uint32_t offset = u << 22;
                bool second = (cfg & 0x4000u) && u >= units / 2;
                bool dual = (size == (8u << 20) || size == (32u << 20) || size == (64u << 20));
                if (second && !dual) {
                    m->unit[idx] = NULL;
                    m->unit_kind[idx] = IP22_UNIT_EMPTY;
                    continue;
                }
                if (dual) {
                    uint32_t half = size / 2;
                    offset = (offset & (half - 1)) + (second ? half : 0);
                }
                m->unit[idx] = ram + (offset & (size - 1));
                m->unit_kind[idx] = IP22_UNIT_RAM;
            } else {
                m->unit[idx] = NULL;
                m->unit_kind[idx] = IP22_UNIT_EMPTY;
            }
        }
    }
}

static bool dma_read_ram(ip22_t *m, uint32_t pa, uint8_t *dst, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        uint32_t a = pa + i;
        if (a < 0x80000u) a += 0x08000000u;
        if (a >= 0x40000000u) return false;
        const uint8_t *u = m->unit[a >> 22];
        if (!u) return false;
        dst[i] = u[(a & 0x3FFFFFu) ^ 3];
    }
    return true;
}

static bool dma_write_ram(ip22_t *m, uint32_t pa, const uint8_t *src, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        uint32_t a = pa + i;
        if (a < 0x80000u) a += 0x08000000u;
        if (a >= 0x40000000u) return false;
        uint8_t *u = m->unit[a >> 22];
        if (!u) return false;
        u[(a & 0x3FFFFFu) ^ 3] = src[i];
    }
    return true;
}

/* ---- INT3 Interrupt Controller ---- */

static void update_irqs(ip22_t *m)
{
    for (int i = 0; i < 2; i++) {
        uint64_t r = pit8254_rises(&m->pit, i, m->cpu.clk);
        if (r != m->timer_seen[i]) {
            m->timer_seen[i] = r;
            m->timer[i] = true;
        }
    }
    uint8_t l0 = m->local0 & m->local0_mask;
    uint8_t l1 = m->local1 & m->local1_mask;
    /* R4600 IP2..IP7: IP2=Local0, IP3=Local1, IP4=Timer0, IP5=Timer1, IP6=BusErr, IP7=CP0 Count */
    uint8_t lines = 0;
    if (l0) lines |= (1u << 0);
    if (l1) lines |= (1u << 1);
    if (m->timer[0]) lines |= (1u << 2);
    if (m->timer[1]) lines |= (1u << 3);
    mips_set_irq(&m->cpu, lines);
}

static void set_l0(ip22_t *m, uint8_t bit, bool on)
{
    if (on) m->local0 |= bit;
    else m->local0 &= (uint8_t)~bit;
    update_irqs(m);
}

static void set_l1(ip22_t *m, uint8_t bit, bool on)
{
    if (on) m->local1 |= bit;
    else m->local1 &= (uint8_t)~bit;
    update_irqs(m);
}

/* ---- 8042 PS/2 Keyboard & Mouse Controller ---- */

static void kbd_queue_push(ip22_t *m, uint8_t byte, bool aux)
{
    if ((uint8_t)(m->kbd_q_head - m->kbd_q_tail) < sizeof(m->kbd_q)) {
        unsigned idx = m->kbd_q_head++ % sizeof(m->kbd_q);
        m->kbd_q[idx] = byte;
        m->kbd_q_aux[idx] = aux ? 1 : 0;
    }
    if (!(m->kbd_status & 0x01u) && m->kbd_q_tail != m->kbd_q_head) {
        unsigned idx = m->kbd_q_tail++ % sizeof(m->kbd_q);
        m->kbd_out_buf = m->kbd_q[idx];
        m->kbd_out_aux = m->kbd_q_aux[idx] != 0;
        m->kbd_status |= 0x01u;
        if (m->kbd_out_aux) m->kbd_status |= 0x20u;
        else m->kbd_status &= (uint8_t)~0x20u;
        if ((m->kbd_out_aux && (m->kbd_cmd_byte & 0x02u)) ||
            (!m->kbd_out_aux && (m->kbd_cmd_byte & 0x01u))) {
            set_l1(m, L1_KBD_MOUSE, true);
        }
    }
}

static uint8_t kbd_read_data(ip22_t *m)
{
    uint8_t v = m->kbd_out_buf;
    m->kbd_status &= (uint8_t)~0x21u;
    set_l1(m, L1_KBD_MOUSE, false);
    if (m->kbd_q_tail != m->kbd_q_head) {
        unsigned idx = m->kbd_q_tail++ % sizeof(m->kbd_q);
        m->kbd_out_buf = m->kbd_q[idx];
        m->kbd_out_aux = m->kbd_q_aux[idx] != 0;
        m->kbd_status |= 0x01u;
        if (m->kbd_out_aux) m->kbd_status |= 0x20u;
        if ((m->kbd_out_aux && (m->kbd_cmd_byte & 0x02u)) ||
            (!m->kbd_out_aux && (m->kbd_cmd_byte & 0x01u))) {
            set_l1(m, L1_KBD_MOUSE, true);
        }
    }
    return v;
}

static void kbd_write_cmd(ip22_t *m, uint8_t cmd)
{
    m->kbd_pending_cmd = 0;
    switch (cmd) {
    case 0x20: kbd_queue_push(m, m->kbd_cmd_byte, false); break;
    case 0x60: m->kbd_pending_cmd = 0x60; break;
    case 0xAA: kbd_queue_push(m, 0x55, false); break;  /* self-test pass */
    case 0xAB: kbd_queue_push(m, 0x00, false); break;  /* kbd port test pass */
    case 0xA9: kbd_queue_push(m, 0x00, false); break;  /* aux port test pass */
    case 0xD4: m->kbd_pending_cmd = 0xD4; break;       /* write to aux mouse */
    default: break;
    }
}

static void kbd_write_data(ip22_t *m, uint8_t val)
{
    if (m->kbd_pending_cmd == 0x60) {
        m->kbd_cmd_byte = val;
        m->kbd_pending_cmd = 0;
        return;
    }
    if (m->kbd_pending_cmd == 0xD4) {
        m->kbd_pending_cmd = 0;
        /* PS/2 mouse commands */
        if (val == 0xFF) {
            kbd_queue_push(m, 0xFA, true);
            kbd_queue_push(m, 0xAA, true);
            kbd_queue_push(m, 0x00, true);
        } else if (val == 0xF2) {
            kbd_queue_push(m, 0xFA, true);
            kbd_queue_push(m, 0x00, true);
        } else {
            kbd_queue_push(m, 0xFA, true);
        }
        return;
    }
    /* PS/2 keyboard commands */
    if (val == 0xFF) {
        kbd_queue_push(m, 0xFA, false);
        kbd_queue_push(m, 0xAA, false);
    } else if (val == 0xF2) {
        kbd_queue_push(m, 0xFA, false);
        kbd_queue_push(m, 0xAB, false);
        kbd_queue_push(m, 0x83, false);
    } else {
        kbd_queue_push(m, 0xFA, false);
    }
}

/* ---- DS1286 RTC ---- */

static inline uint8_t to_bcd(int v)
{
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

static void ds1286_seed(ip22_t *m, int64_t sec)
{
    time_t t = (time_t)sec;
    struct tm *tm = localtime(&t);
    if (!tm) return;
    m->ds1286[0] = 0;
    m->ds1286[1] = to_bcd(tm->tm_sec);
    m->ds1286[2] = to_bcd(tm->tm_min);
    m->ds1286[4] = to_bcd(tm->tm_hour);
    m->ds1286[6] = (uint8_t)(tm->tm_wday + 1);
    m->ds1286[8] = to_bcd(tm->tm_mday);
    m->ds1286[9] = to_bcd(tm->tm_mon + 1);
    m->ds1286[10] = to_bcd(tm->tm_year % 100);
    m->ds1286[11] = 0x80u; /* TE=1, OSC=0 (running) */
}

static uint8_t ds1286_read(ip22_t *m, unsigned reg)
{
    reg &= 0x3Fu;
    if ((reg == 0 || reg == 1) && (m->ds1286[11] & 0x80u)) {
        uint64_t cs_total = (m->cpu.clk - m->rtc_base_clk) / (m->info->cpu_hz / 100u);
        if (reg == 0) {
            return to_bcd((int)(cs_total % 100u));
        }
        int base_sec = ((m->ds1286[1] >> 4) * 10) + (m->ds1286[1] & 0x0F);
        int sec = (int)((base_sec + (cs_total / 100u)) % 60u);
        return to_bcd(sec);
    }
    return m->ds1286[reg];
}

static void ds1286_write(ip22_t *m, unsigned reg, uint8_t v)
{
    reg &= 0x3Fu;
    m->ds1286[reg] = v;
    if (reg == 1) {
        m->rtc_base_clk = m->cpu.clk;
    }
}

/* ---- ESCC / SCSI / Ethernet callbacks ---- */

static void scc_tx(void *ctx, int ch, uint8_t byte)
{
    ip22_t *m = ctx;
    if (m->cfg.serial_tx) {
        m->cfg.serial_tx(m->cfg.ctx, ch == Z8530_B ? IP22_PORT1 : IP22_PORT2, byte);
    }
}

static void scc_irq(void *ctx, bool on)
{
    set_l0((ip22_t *)ctx, L0_DUART, on);
}

static void scsi_irq(void *ctx, bool on)
{
    set_l0((ip22_t *)ctx, L0_SCSI0, on);
}

static void scsi1_irq(void *ctx, bool on)
{
    set_l0((ip22_t *)ctx, L0_SCSI1, on);
}

static uint32_t scsi_dma(void *ctx, bool to_mem, uint8_t *buf, uint32_t len)
{
    ip22_t *m = ctx;
    if (!(m->hpc_scsi_ctrl & 0x10u)) { /* HPC3_SCTRL_ACTIVE */
        return 0;
    }
    uint32_t moved = 0;
    int empty = 0;
    while (moved < len && (m->hpc_scsi_ctrl & 0x10u)) {
        uint32_t bc = m->hpc_scsi_bc & 0x3FFFu;
        if (bc == 0) {
            if ((m->hpc_scsi_bc & 0x80000000u) || ++empty > 64) {
                m->hpc_scsi_ctrl &= ~0x10u;
                break;
            }
            /* Fetch next 12-byte HPC3 descriptor: cbp, bc, nbdp */
            uint8_t d[12];
            if (!dma_read_ram(m, m->hpc_scsi_nbdp, d, 12)) {
                m->hpc_scsi_ctrl &= ~0x10u;
                break;
            }
            m->hpc_scsi_cbp = be_get(d, 4);
            m->hpc_scsi_bc = be_get(d + 4, 4);
            m->hpc_scsi_nbdp = be_get(d + 8, 4);
            continue;
        }
        uint32_t chunk = bc;
        if (chunk > len - moved) chunk = len - moved;
        bool ok = to_mem ? dma_write_ram(m, m->hpc_scsi_cbp, buf + moved, chunk)
                         : dma_read_ram(m, m->hpc_scsi_cbp, buf + moved, chunk);
        if (!ok) {
            m->hpc_scsi_ctrl &= ~0x10u;
            break;
        }
        m->hpc_scsi_cbp += chunk;
        m->hpc_scsi_bc = (m->hpc_scsi_bc & ~0x3FFFu) | ((bc - chunk) & 0x3FFFu);
        moved += chunk;
        if (bc == chunk && (m->hpc_scsi_bc & 0x80000000u)) {
            m->hpc_scsi_ctrl &= ~0x10u;
        }
    }
    return moved;
}

/* ---- HPC3 + IOC2 register dispatch (0x1FB80000..0x1FBFFFFF) ---- */

static int hpc3_read(ip22_t *m, uint32_t pa, int size, uint32_t *v)
{
    uint32_t off = pa - 0x1FB80000u;
    uint32_t word = 0;

    if (off >= 0x10000u && off < 0x14000u) {
        switch (off) {
        case 0x10000u: word = m->hpc_scsi_cbp; break;
        case 0x10004u: word = m->hpc_scsi_nbdp; break;
        case 0x11000u: word = m->hpc_scsi_bc; break;
        case 0x11004u: word = m->hpc_scsi_ctrl; break;
        case 0x11008u: word = m->hpc_scsi_gio; break;
        case 0x1100Cu: word = m->hpc_scsi_dev; break;
        case 0x11010u: word = m->hpc_scsi_dmacfg; break;
        case 0x11014u: word = m->hpc_scsi_piocfg; break;
        default: word = 0; break;
        }
        *v = lanes_get(word, pa, size);
        return 0;
    }
    if (off >= 0x14000u && off < 0x18000u) {
        switch (off) {
        case 0x14000u: word = m->hpc_scsi1_cbp; break;
        case 0x14004u: word = m->hpc_scsi1_nbdp; break;
        case 0x15000u: word = m->hpc_scsi1_bc; break;
        case 0x15004u: word = m->hpc_scsi1_ctrl; break;
        case 0x15008u: word = m->hpc_scsi1_gio; break;
        case 0x1500Cu: word = m->hpc_scsi1_dev; break;
        case 0x15010u: word = m->hpc_scsi1_dmacfg; break;
        case 0x15014u: word = m->hpc_scsi1_piocfg; break;
        default: word = 0; break;
        }
        *v = lanes_get(word, pa, size);
        return 0;
    }
    if (off >= 0x18000u && off < 0x1C000u) {
        switch (off) {
        case 0x18000u: word = m->hpc_enet_rx_cbp; break;
        case 0x18004u: word = m->hpc_enet_rx_nbdp; break;
        case 0x19000u: word = m->hpc_enet_rx_bc; break;
        case 0x19004u: word = m->hpc_enet_rx_ctrl; break;
        case 0x1A000u: word = m->hpc_enet_tx_cbp; break;
        case 0x1A004u: word = m->hpc_enet_tx_nbdp; break;
        case 0x1B000u: word = m->hpc_enet_tx_bc; break;
        case 0x1B004u: word = m->hpc_enet_tx_ctrl; break;
        case 0x1B800u: word = m->hpc_enet_reset; break;
        case 0x1B804u: word = m->hpc_enet_dmacfg; break;
        case 0x1B808u: word = m->hpc_enet_piocfg; break;
        default: word = 0; break;
        }
        *v = lanes_get(word, pa, size);
        return 0;
    }
    if (off == 0x20004u) {
        *v = lanes_get(m->hpc_misc, pa, size);
        return 0;
    }
    if (off == 0x20008u || off == 0x2000Bu) {
        uint8_t r = (uint8_t)((m->hpc_eeprom_reg & ~0x10u) |
                              (eeprom93cs56_q(&m->eeprom, m->cpu.clk) ? 0x10u : 0u));
        *v = size == 1 ? r : lanes_get(r, pa, size);
        return 0;
    }
    /* WD33C93B SCSI0 (0x40000..0x40007) & SCSI1 (0x48000..0x48007) */
    if (off >= 0x40000u && off < 0x40008u) {
        uint8_t b = wd33c93_read(&m->scsi, (off >> 2) & 1u, m->cpu.clk);
        *v = size == 1 ? b : lanes_get(b, pa, size);
        return 0;
    }
    if (off >= 0x48000u && off < 0x48008u) {
        uint8_t b = wd33c93_read(&m->scsi1, (off >> 2) & 1u, m->cpu.clk);
        *v = size == 1 ? b : lanes_get(b, pa, size);
        return 0;
    }
    /* Seeq 8003 Ethernet */
    if (off >= 0x54000u && off < 0x54040u) {
        uint8_t b = seeq8003_read(&m->seeq, (int)((off - 0x54000u) >> 2));
        *v = size == 1 ? b : lanes_get(b, pa, size);
        return 0;
    }
    /* HAL2 audio register stubs (0x58000 = REV, 0x58010 = ISR) */
    if (off >= 0x58000u && off < 0x58100u) {
        unsigned r = (off - 0x58000u) >> 2;
        if (r == 0) word = 0x00004011u;                 /* HAL2 revision */
        else if (r == 4) word = m->hal2_regs[4] & ~1u;  /* ISR: TSTATUS=0 (ready) */
        else word = m->hal2_regs[r & 63];
        *v = lanes_get(word, pa, size);
        return 0;
    }
    /* IOC2 (0x59800..0x598FF) */
    if (off >= 0x59800u && off < 0x59900u) {
        uint32_t ioff = off & 0xFCu;
        uint8_t b = 0;
        if (ioff >= 0x30u && ioff <= 0x3Cu) {
            int ch = (ioff >= 0x38u) ? Z8530_A : Z8530_B;
            bool data = ((ioff >> 2) & 1u) != 0;
            b = escc_read(&m->scc, ch, data, m->cpu.clk);
        } else if (ioff == 0x40u) {
            b = kbd_read_data(m);
        } else if (ioff == 0x44u) {
            b = m->kbd_status;
        } else if (ioff == 0x50u) {
            b = m->ioc_panel;
        } else if (ioff == 0x58u) {
            /* SYSID: bit 5 = 1 (Guiness/Indy IOC2), bits 0..3 = board rev 1 */
            b = 0x21u;
        } else if (ioff == 0x70u) {
            b = m->ioc_reset;
        } else if (ioff == 0x74u) {
            b = m->ioc_write;
        } else if (ioff >= 0x80u && ioff < 0xB0u) {
            /* INT3 registers */
            update_irqs(m);
            switch (ioff) {
            case 0x80u: b = m->local0; break;
            case 0x84u: b = m->local0_mask; break;
            case 0x88u: b = m->local1; break;
            case 0x8Cu: b = m->local1_mask; break;
            case 0x90u: b = 0; break;
            case 0x94u: b = m->map_mask0; break;
            case 0x98u: b = m->map_mask1; break;
            case 0x9Cu: b = m->int3_config; break;
            case 0xA0u: b = (uint8_t)((m->timer[0] ? 1 : 0) | (m->timer[1] ? 2 : 0)); break;
            default: b = 0; break;
            }
        } else if (ioff >= 0xB0u && ioff <= 0xBCu) {
            b = pit8254_read(&m->pit, (int)((ioff - 0xB0u) >> 2), m->cpu.clk);
        }
        *v = size == 1 ? b : lanes_get(b, pa, size);
        return 0;
    }
    /* DS1286 RTC & NVRAM */
    if (off >= 0x60000u && off < 0x60100u) {
        uint8_t b = ds1286_read(m, (off - 0x60000u) >> 2);
        *v = size == 1 ? b : lanes_get(b, pa, size);
        return 0;
    }
    *v = 0;
    return 0;
}

static void hpc3_write(ip22_t *m, uint32_t pa, int size, uint32_t v)
{
    uint32_t off = pa - 0x1FB80000u;
    uint8_t b = (uint8_t)(size == 1 ? v : lanes_get(v, pa | 3u, 1));

    if (off >= 0x10000u && off < 0x14000u) {
        switch (off) {
        case 0x10000u: m->hpc_scsi_cbp = lanes_put(m->hpc_scsi_cbp, pa, size, v); break;
        case 0x10004u: m->hpc_scsi_nbdp = lanes_put(m->hpc_scsi_nbdp, pa, size, v); break;
        case 0x11000u: m->hpc_scsi_bc = lanes_put(m->hpc_scsi_bc, pa, size, v); break;
        case 0x11004u: {
            m->hpc_scsi_ctrl = lanes_put(m->hpc_scsi_ctrl, pa, size, v);
            if (m->hpc_scsi_ctrl & 0x40u) { /* HPC3_SCTRL_CRESET */
                wd33c93_reset(&m->scsi, m->cpu.clk);
                m->hpc_scsi_ctrl &= ~0x18u;
                m->hpc_scsi_bc = 0;
            } else if (m->hpc_scsi_ctrl & 0x08u) { /* HPC3_SCTRL_FLUSH */
                m->hpc_scsi_ctrl &= ~0x18u;
            } else if (m->hpc_scsi_ctrl & 0x10u) { /* HPC3_SCTRL_ACTIVE */
                m->hpc_scsi_bc = 0;
                wd33c93_dma_ready(&m->scsi, m->cpu.clk);
            }
            break;
        }
        case 0x11008u: m->hpc_scsi_gio = lanes_put(m->hpc_scsi_gio, pa, size, v); break;
        case 0x1100Cu: m->hpc_scsi_dev = lanes_put(m->hpc_scsi_dev, pa, size, v); break;
        case 0x11010u: m->hpc_scsi_dmacfg = lanes_put(m->hpc_scsi_dmacfg, pa, size, v); break;
        case 0x11014u: m->hpc_scsi_piocfg = lanes_put(m->hpc_scsi_piocfg, pa, size, v); break;
        default: break;
        }
        return;
    }
    if (off >= 0x14000u && off < 0x18000u) {
        switch (off) {
        case 0x14000u: m->hpc_scsi1_cbp = lanes_put(m->hpc_scsi1_cbp, pa, size, v); break;
        case 0x14004u: m->hpc_scsi1_nbdp = lanes_put(m->hpc_scsi1_nbdp, pa, size, v); break;
        case 0x15000u: m->hpc_scsi1_bc = lanes_put(m->hpc_scsi1_bc, pa, size, v); break;
        case 0x15004u: m->hpc_scsi1_ctrl = lanes_put(m->hpc_scsi1_ctrl, pa, size, v); break;
        case 0x15008u: m->hpc_scsi1_gio = lanes_put(m->hpc_scsi1_gio, pa, size, v); break;
        case 0x1500Cu: m->hpc_scsi1_dev = lanes_put(m->hpc_scsi1_dev, pa, size, v); break;
        case 0x15010u: m->hpc_scsi1_dmacfg = lanes_put(m->hpc_scsi1_dmacfg, pa, size, v); break;
        case 0x15014u: m->hpc_scsi1_piocfg = lanes_put(m->hpc_scsi1_piocfg, pa, size, v); break;
        default: break;
        }
        return;
    }
    if (off >= 0x18000u && off < 0x1C000u) {
        switch (off) {
        case 0x18000u: m->hpc_enet_rx_cbp = lanes_put(m->hpc_enet_rx_cbp, pa, size, v); break;
        case 0x18004u: m->hpc_enet_rx_nbdp = lanes_put(m->hpc_enet_rx_nbdp, pa, size, v); break;
        case 0x19000u: m->hpc_enet_rx_bc = lanes_put(m->hpc_enet_rx_bc, pa, size, v); break;
        case 0x19004u: m->hpc_enet_rx_ctrl = lanes_put(m->hpc_enet_rx_ctrl, pa, size, v); break;
        case 0x1A000u: m->hpc_enet_tx_cbp = lanes_put(m->hpc_enet_tx_cbp, pa, size, v); break;
        case 0x1A004u: m->hpc_enet_tx_nbdp = lanes_put(m->hpc_enet_tx_nbdp, pa, size, v); break;
        case 0x1B000u: m->hpc_enet_tx_bc = lanes_put(m->hpc_enet_tx_bc, pa, size, v); break;
        case 0x1B004u: m->hpc_enet_tx_ctrl = lanes_put(m->hpc_enet_tx_ctrl, pa, size, v); break;
        case 0x1B800u: m->hpc_enet_reset = lanes_put(m->hpc_enet_reset, pa, size, v); break;
        case 0x1B804u: m->hpc_enet_dmacfg = lanes_put(m->hpc_enet_dmacfg, pa, size, v); break;
        case 0x1B808u: m->hpc_enet_piocfg = lanes_put(m->hpc_enet_piocfg, pa, size, v); break;
        default: break;
        }
        return;
    }
    if (off == 0x20004u) {
        m->hpc_misc = lanes_put(m->hpc_misc, pa, size, v);
        return;
    }
    if (off == 0x20008u || off == 0x2000Bu) {
        m->hpc_eeprom_reg = b;
        /* HPC3 EEPROM pins: bit 1=CS, bit 2=SK, bit 3=DI, bit 0=PRE */
        eeprom93cs56_pins(&m->eeprom, (b & 2u) != 0, (b & 4u) != 0, (b & 8u) != 0,
                          (b & 1u) != 0, true, m->cpu.clk);
        return;
    }
    if (off >= 0x40000u && off < 0x40008u) {
        wd33c93_write(&m->scsi, (off >> 2) & 1u, b, m->cpu.clk);
        return;
    }
    if (off >= 0x48000u && off < 0x48008u) {
        wd33c93_write(&m->scsi1, (off >> 2) & 1u, b, m->cpu.clk);
        return;
    }
    if (off >= 0x54000u && off < 0x54040u) {
        seeq8003_write(&m->seeq, (int)((off - 0x54000u) >> 2), b);
        return;
    }
    if (off >= 0x58000u && off < 0x58100u) {
        unsigned r = (off - 0x58000u) >> 2;
        m->hal2_regs[r & 63] = lanes_put(m->hal2_regs[r & 63], pa, size, v);
        return;
    }
    if (off >= 0x59800u && off < 0x59900u) {
        uint32_t ioff = off & 0xFCu;
        if (ioff >= 0x30u && ioff <= 0x3Cu) {
            int ch = (ioff >= 0x38u) ? Z8530_A : Z8530_B;
            bool data = ((ioff >> 2) & 1u) != 0;
            escc_write(&m->scc, ch, data, b, m->cpu.clk);
        } else if (ioff == 0x40u) {
            kbd_write_data(m, b);
        } else if (ioff == 0x44u) {
            kbd_write_cmd(m, b);
        } else if (ioff == 0x50u) {
            m->ioc_panel = b;
        } else if (ioff == 0x70u) {
            m->ioc_reset = b;
        } else if (ioff == 0x74u) {
            m->ioc_write = b;
        } else if (ioff >= 0x80u && ioff < 0xB0u) {
            switch (ioff) {
            case 0x84u: m->local0_mask = b; break;
            case 0x8Cu: m->local1_mask = b; break;
            case 0x94u: m->map_mask0 = b; break;
            case 0x98u: m->map_mask1 = b; break;
            case 0x9Cu: m->int3_config = b; break;
            case 0xA0u:
                if (b & 1u) m->timer[0] = false;
                if (b & 2u) m->timer[1] = false;
                break;
            default: break;
            }
            update_irqs(m);
        } else if (ioff >= 0xB0u && ioff <= 0xBCu) {
            pit8254_write(&m->pit, (int)((ioff - 0xB0u) >> 2), b, m->cpu.clk);
            update_irqs(m);
        }
        return;
    }
    if (off >= 0x60000u && off < 0x60100u) {
        ds1286_write(m, (off - 0x60000u) >> 2, b);
    }
}

/* ---- CPU bus ---- */

static inline uint32_t ram_alias(uint32_t pa)
{
    return pa < 0x80000u ? pa + 0x08000000u : pa;
}

static int bus_read(void *ctx, uint32_t pa, int size, uint32_t *v)
{
    ip22_t *m = ctx;
    uint32_t a = ram_alias(pa);
    if (a < 0x40000000u && m->unit_kind[a >> 22] != IP22_UNIT_NONE) {
        unsigned idx = a >> 22;
        const uint8_t *u = m->unit[idx];
        if (u) {
            m->cpu.clk += WAIT_RAM;
            *v = ram_get(u, a & 0x3FFFFFu, size);
            return 0;
        }
        m->cpu.clk += WAIT_RAM;
        *v = lanes_get(m->floating, a, size);
        return 0;
    }
    if (pa - 0x1FC00000u < m->info->prom_bytes) {
        m->cpu.clk += WAIT_PROM;
        *v = be_get(m->cfg.prom + (pa - 0x1FC00000u), size);
        return 0;
    }
    if (pa >= 0x1F0F0000u && pa < 0x1F0F2000u) {
        m->cpu.clk += WAIT_GFX;
        if (m->cfg.gfx) {
            *v = lanes_get(newport_read(m->cfg.gfx, pa - 0x1F0F0000u, size), pa, size);
            return 0;
        }
        return 1;
    }
    if (pa >= 0x1FA00000u && pa < 0x1FB00000u) {
        m->cpu.clk += WAIT_IO;
        uint32_t off = pa - 0x1FA00000u;
        uint32_t word;
        if ((off & ~7u) == 0x1000u) {
            word = (uint32_t)(m->cpu.clk / 10u); /* 10 MHz RPSS counter */
        } else if ((off & ~7u) == 0x0018u) {
            word = 0x00000005u; /* MC rev 5, no EISA (Indy/Guiness) */
        } else if (off >= 0x2000u && off < 0x2100u) {
            unsigned r = (off - 0x2000u) >> 3;
            word = m->mc_dma[r];
            if (r == 9 && (word & 0x40u)) {
                /* First poll sees RUNNING=1, subsequent polls see DONE (0) */
                m->mc_dma[9] &= ~0x40u;
                m->mc_dma[8] = 0x40u;
            }
        } else {
            unsigned reg = off >> 3;
            word = reg < 64 ? m->mc[reg] : 0;
        }
        *v = lanes_get(word, pa, size);
        return 0;
    }
    if (pa >= 0x1FB80000u && pa < 0x1FC00000u) {
        m->cpu.clk += WAIT_IO;
        return hpc3_read(m, pa, size, v);
    }
    /* EISA I/O window (0x00080000..0x000FFFFF) and unpopulated GIO64 slots
     * (0x1F000000..0x1F7FFFFF, excluding Newport 0x1F0F0000..0x1F0F1FFF handled above):
     * return 0 without DBE so IRIX 6.2 MgrasProbe / early_init do not double-panic. */
    if ((pa >= 0x00080000u && pa < 0x00100000u) ||
        (pa >= 0x1F000000u && pa < 0x1F800000u)) {
        *v = 0;
        return 0;
    }
    return 1;
}

static int bus_fetch(void *ctx, uint32_t pa, uint32_t *word)
{
    return bus_read(ctx, pa, 4, word);
}

static void bus_write(void *ctx, uint32_t pa, int size, uint32_t v)
{
    ip22_t *m = ctx;
    uint32_t a = ram_alias(pa);
    if (a < 0x40000000u && m->unit_kind[a >> 22] != IP22_UNIT_NONE) {
        unsigned idx = a >> 22;
        uint8_t *u = m->unit[idx];
        m->floating = lanes_put(m->floating, a, size, v);
        if (u) {
            ram_put(u, a & 0x3FFFFFu, size, v);
        }
        return;
    }
    if (pa >= 0x1F0F0000u && pa < 0x1F0F2000u) {
        if (m->cfg.gfx) {
            newport_write(m->cfg.gfx, pa - 0x1F0F0000u, size, v);
        }
        return;
    }
    if (pa >= 0x1FA00000u && pa < 0x1FB00000u) {
        uint32_t off = pa - 0x1FA00000u;
        if (off >= 0x2000u && off < 0x2100u) {
            unsigned r = (off - 0x2000u) >> 3;
            m->mc_dma[r] = lanes_put(m->mc_dma[r], pa, size, v);
            /* Trigger VDMA on DMA_GIO_ADRSS (0x2028 -> r=5) or DMA_STDMA (0x2050 -> r=10) */
            if (r == 5 || r == 10) {
                m->mc_dma[9] = 0x40u;       /* DMA_RUN: RUNNING (clears after first poll) */
                m->mc_dma[8] = 0;           /* DMA_CAUSE */
            }
            return;
        }
        unsigned reg = off >> 3;
        if (reg < 64) {
            m->mc[reg] = lanes_put(m->mc[reg], pa, size, v);
            if (reg == 0xC0 / 8 || reg == 0xC8 / 8) {
                m->memcfg[reg - 0xC0 / 8] = m->mc[reg];
                map_memory(m);
            } else if (reg == 0x00 / 8 && (m->mc[0] & 0x00050000u)) { /* WRESETPMEM | WRESETDMEM */
                m->reset_pending = true;
            }
        }
        return;
    }
    if (pa >= 0x1FB80000u && pa < 0x1FC00000u) {
        hpc3_write(m, pa, size, v);
    }
}

static int bus_peek(void *ctx, uint32_t pa, uint32_t *word)
{
    ip22_t *m = ctx;
    uint32_t a = ram_alias(pa);
    if (a < 0x40000000u) {
        const uint8_t *u = m->unit[a >> 22];
        if (u) {
            *word = ram_get(u, a & 0x3FFFFCu, 4);
            return 0;
        }
    }
    if (pa - 0x1FC00000u < m->info->prom_bytes) {
        *word = be_get(m->cfg.prom + ((pa - 0x1FC00000u) & ~3u), 4);
        return 0;
    }
    return 1;
}

/* ---- Public API ---- */

bool ip22_memory_banks(unsigned mb, uint8_t bank_mb[IP22_BANKS])
{
    memset(bank_mb, 0, IP22_BANKS);
    static const struct { unsigned mb; uint8_t b[4]; } s_sets[] = {
        {  16, { 16,  0,  0,  0 } },
        {  32, { 32,  0,  0,  0 } },
        {  48, { 32, 16,  0,  0 } },
        {  64, { 32, 32,  0,  0 } },
        {  96, { 32, 32, 32,  0 } },
        { 128, { 64, 64,  0,  0 } },
    };
    for (size_t i = 0; i < sizeof(s_sets) / sizeof(s_sets[0]); i++) {
        if (s_sets[i].mb == mb) {
            memcpy(bank_mb, s_sets[i].b, 4);
            return true;
        }
    }
    return false;
}

size_t ip22_cache_bytes(void)
{
    return mips_cache_bytes(&s_r4600);
}

void ip22_init(ip22_t *m, const ip22_config_t *cfg)
{
    memset(m, 0, sizeof(*m));
    m->cfg = *cfg;
    m->info = sgi_model_info(SGI_INDY);
    m->clk_us = m->info->cpu_hz / 1000000u;

    const mips_bus_t bus = {
        .ctx = m, .fetch = bus_fetch, .read = bus_read, .write = bus_write, .peek = bus_peek,
        .ram = NULL, .ram_units = 0, .ram_shift = 22, .ram_last = &m->floating,
        .ram_read_wait = WAIT_RAM,
    };
    mips_init(&m->cpu, &s_r4600, &bus, cfg->cache_mem);
    m->cpu.wait_skip = false;

    const pit8254_clock_t clocks[3] = {
        { .src = 2 }, { .src = 2 }, { .src = PIT8254_STEADY, .period = m->clk_us },
    };
    pit8254_init(&m->pit, clocks);

    z8530_config_t scc = {
        .pclk = 10000000, .rtxc = 3686400, .time_hz = m->info->cpu_hz,
        .ctx = m, .tx = scc_tx, .irq = scc_irq,
    };
    escc_init(&m->scc, &scc);

    wd33c93_config_t scsi = {
        .clock_hz = SCSI_HZ, .time_hz = m->info->cpu_hz,
        .ctx = m, .irq = scsi_irq, .dma = scsi_dma,
    };
    memcpy(scsi.bus, cfg->scsi, sizeof(scsi.bus));
    wd33c93_init(&m->scsi, &scsi);

    wd33c93_config_t scsi1 = {
        .clock_hz = SCSI_HZ, .time_hz = m->info->cpu_hz,
        .ctx = m, .irq = scsi1_irq, .dma = NULL,
    };
    wd33c93_init(&m->scsi1, &scsi1);

    eeprom93cs56_init(&m->eeprom, cfg->nvram, (uint64_t)EEPROM_WRITE_US * m->clk_us);
    m->rtc_base_sec = cfg->time_now ? cfg->time_now(cfg->ctx) : 820454400; /* 1996-01-01 */
    m->rtc_base_clk = 0;
    ds1286_seed(m, m->rtc_base_sec);

    ip22_reset(m);
}

void ip22_reset(ip22_t *m)
{
    memset(m->mc, 0, sizeof(m->mc));
    m->memcfg[0] = m->memcfg[1] = 0;
    map_memory(m);
    m->local0 = m->local1 = 0;
    m->local0_mask = m->local1_mask = m->map_mask0 = m->map_mask1 = m->int3_config = 0;
    m->timer[0] = m->timer[1] = false;
    for (int i = 0; i < 2; i++) {
        m->timer_seen[i] = pit8254_rises(&m->pit, i, m->cpu.clk);
    }
    m->kbd_status = 0x14u; /* system flag + keyboard unlocked */
    m->kbd_cmd_byte = 0x45u;
    m->kbd_pending_cmd = 0;
    m->kbd_q_head = m->kbd_q_tail = 0;
    m->ioc_panel = 0xFFu;
    m->reset_pending = false;
    seeq8003_reset(&m->seeq);
    wd33c93_reset(&m->scsi, m->cpu.clk);
    wd33c93_reset(&m->scsi1, m->cpu.clk);
    escc_reset(&m->scc, m->cpu.clk);
    if (m->cfg.gfx) {
        newport_reset(m->cfg.gfx);
    }
    mips_reset(&m->cpu);
    update_irqs(m);
    m->resets++;
    logf_(m, "IP24 reset #%u", (unsigned)m->resets);
}

void ip22_run(ip22_t *m, uint64_t target_clk)
{
    const uint64_t slice = m->clk_us * 500u; /* 0.5 ms slice */
    while (m->cpu.clk < target_clk) {
        uint64_t next = m->cpu.clk + slice;
        if (next > target_clk) next = target_clk;
        mips_run(&m->cpu, next);
        escc_sync(&m->scc, m->cpu.clk);
        wd33c93_sync(&m->scsi, m->cpu.clk);
        wd33c93_sync(&m->scsi1, m->cpu.clk);
        update_irqs(m);
        if (m->reset_pending) {
            ip22_reset(m);
        }
    }
    if (m->cfg.gfx) {
        newport_vblank(m->cfg.gfx, true);
        if (m->cfg.gfx->vblank_irq) {
            m->cfg.gfx->vblank_irq = false;
            set_l1(m, L1_RETRACE, true);
        }
        newport_vblank(m->cfg.gfx, false);
    }
}

bool ip22_serial_input(ip22_t *m, int line, uint8_t byte)
{
    int ch = (line == IP22_PORT1) ? Z8530_B : Z8530_A;
    bool ok = escc_receive(&m->scc, ch, byte, m->cpu.clk);
    update_irqs(m);
    return ok;
}

/* USB HID usage -> PS/2 Set 3 scan code (native SGI Indy / IRIX mode) */
static uint8_t hid_to_ps2_set3(uint8_t u)
{
    static const uint8_t t[128] = {
        [0x04]=0x1C,[0x05]=0x32,[0x06]=0x21,[0x07]=0x23,[0x08]=0x24,[0x09]=0x2B,[0x0A]=0x34,[0x0B]=0x33,
        [0x0C]=0x43,[0x0D]=0x3B,[0x0E]=0x42,[0x0F]=0x4B,[0x10]=0x3A,[0x11]=0x31,[0x12]=0x44,[0x13]=0x4D,
        [0x14]=0x15,[0x15]=0x2D,[0x16]=0x1B,[0x17]=0x2C,[0x18]=0x3C,[0x19]=0x2A,[0x1A]=0x1D,[0x1B]=0x22,
        [0x1C]=0x35,[0x1D]=0x1A,[0x1E]=0x16,[0x1F]=0x1E,[0x20]=0x26,[0x21]=0x25,[0x22]=0x2E,[0x23]=0x36,
        [0x24]=0x3D,[0x25]=0x3E,[0x26]=0x46,[0x27]=0x45,[0x28]=0x5A,[0x29]=0x08,[0x2A]=0x66,[0x2B]=0x0D,
        [0x2C]=0x29,[0x2D]=0x4E,[0x2E]=0x55,[0x2F]=0x54,[0x30]=0x5B,[0x31]=0x5C,[0x33]=0x4C,[0x34]=0x52,
        [0x35]=0x0E,[0x36]=0x41,[0x37]=0x49,[0x38]=0x4A,[0x39]=0x14,[0x3A]=0x07,[0x3B]=0x0F,[0x3C]=0x17,
        [0x3D]=0x1F,[0x3E]=0x27,[0x3F]=0x2F,[0x40]=0x37,[0x41]=0x3F,[0x42]=0x47,[0x43]=0x4F,[0x44]=0x56,
        [0x45]=0x5E,[0x49]=0x67,[0x4A]=0x6E,[0x4B]=0x6F,[0x4C]=0x64,[0x4D]=0x65,[0x4E]=0x6D,[0x4F]=0x6A,
        [0x50]=0x61,[0x51]=0x60,[0x52]=0x63,
    };
    if (u == 0xE0) return 0x11; /* LCtrl */
    if (u == 0xE1) return 0x12; /* LShift */
    if (u == 0xE2) return 0x19; /* LAlt */
    if (u == 0xE4) return 0x58; /* RCtrl */
    if (u == 0xE5) return 0x59; /* RShift */
    if (u == 0xE6) return 0x39; /* RAlt */
    return u < 128 ? t[u] : 0;
}

/* USB HID usage -> PS/2 Set 1 scan code (when 8042 translation bit 6 is set) */
static uint8_t hid_to_ps2_set1(uint8_t u)
{
    static const uint8_t t[128] = {
        [0x04]=0x1E,[0x05]=0x30,[0x06]=0x2E,[0x07]=0x20,[0x08]=0x12,[0x09]=0x21,[0x0A]=0x22,[0x0B]=0x23,
        [0x0C]=0x17,[0x0D]=0x24,[0x0E]=0x25,[0x0F]=0x26,[0x10]=0x32,[0x11]=0x31,[0x12]=0x18,[0x13]=0x19,
        [0x14]=0x10,[0x15]=0x13,[0x16]=0x1F,[0x17]=0x14,[0x18]=0x16,[0x19]=0x2F,[0x1A]=0x11,[0x1B]=0x2D,
        [0x1C]=0x15,[0x1D]=0x2C,[0x1E]=0x02,[0x1F]=0x03,[0x20]=0x04,[0x21]=0x05,[0x22]=0x06,[0x23]=0x07,
        [0x24]=0x08,[0x25]=0x09,[0x26]=0x0A,[0x27]=0x0B,[0x28]=0x1C,[0x29]=0x01,[0x2A]=0x0E,[0x2B]=0x0F,
        [0x2C]=0x39,[0x2D]=0x0C,[0x2E]=0x0D,[0x2F]=0x1A,[0x30]=0x1B,[0x31]=0x2B,[0x33]=0x27,[0x34]=0x28,
        [0x35]=0x29,[0x36]=0x33,[0x37]=0x34,[0x38]=0x35,[0x39]=0x3A,[0x3A]=0x3B,[0x3B]=0x3C,[0x3C]=0x3D,
        [0x3D]=0x3E,[0x3E]=0x3F,[0x3F]=0x40,[0x40]=0x41,[0x41]=0x42,[0x42]=0x43,[0x43]=0x44,[0x44]=0x57,
        [0x45]=0x58,[0x4F]=0x4D,[0x50]=0x4B,[0x51]=0x50,[0x52]=0x48,
    };
    if (u == 0xE0) return 0x1D;
    if (u == 0xE1) return 0x2A;
    if (u == 0xE2) return 0x38;
    if (u == 0xE5) return 0x36;
    return u < 128 ? t[u] : 0;
}

void ip22_ps2_key(ip22_t *m, uint8_t hid_usage, bool pressed)
{
    if (m->kbd_cmd_byte & 0x40u) {
        uint8_t sc = hid_to_ps2_set1(hid_usage);
        if (!sc) return;
        kbd_queue_push(m, (uint8_t)(pressed ? sc : (sc | 0x80u)), false);
    } else {
        uint8_t sc = hid_to_ps2_set3(hid_usage);
        if (!sc) return;
        if (!pressed) {
            kbd_queue_push(m, 0xF0u, false);
        }
        kbd_queue_push(m, sc, false);
    }
}

void ip22_ps2_mouse(ip22_t *m, int dx, int dy, uint8_t buttons)
{
    if (dx < -127) dx = -127;
    if (dx > 127) dx = 127;
    dy = -dy; /* PS/2 Y is upward */
    if (dy < -127) dy = -127;
    if (dy > 127) dy = 127;
    uint8_t b0 = (uint8_t)(0x08u | (buttons & 0x07u) | (dx < 0 ? 0x10u : 0u) | (dy < 0 ? 0x20u : 0u));
    kbd_queue_push(m, b0, true);
    kbd_queue_push(m, (uint8_t)dx, true);
    kbd_queue_push(m, (uint8_t)dy, true);
}

int ip22_net_receive(ip22_t *m, const uint8_t *frame, int len)
{
    (void)m; (void)frame; (void)len;
    return 0;
}

bool ip22_nvram_changed(ip22_t *m)
{
    bool c = m->eeprom.changed;
    m->eeprom.changed = false;
    return c;
}

int ip22_peek(ip22_t *m, uint32_t addr)
{
    uint32_t pa = (addr >= 0x80000000u && addr < 0xC0000000u) ? (addr & 0x1FFFFFFFu) : addr;
    uint32_t w;
    if (bus_peek(m, pa & ~3u, &w) != 0) return -1;
    return (int)lanes_get(w, pa, 1);
}

void ip22_poke(ip22_t *m, uint32_t addr, uint8_t v)
{
    uint32_t pa = (addr >= 0x80000000u && addr < 0xC0000000u) ? (addr & 0x1FFFFFFFu) : addr;
    uint32_t a = ram_alias(pa);
    if (a < 0x40000000u) {
        uint8_t *u = m->unit[a >> 22];
        if (u) ram_put(u, a & 0x3FFFFFu, 1, v);
    }
}

#endif /* MIPS_III */
