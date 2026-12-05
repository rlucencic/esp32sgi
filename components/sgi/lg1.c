/*
 * LG1: REX, the VC1 and the Bt479 (lg1.h). What each part rests on:
 *
 * - REX's registers, their offsets, GO at offset bit 11, the latch to the
 *   DAC and the VC1, the configuration select codes 4-6 (the VC1's address
 *   and system control), XYWIN's 0x08000800 at reset, CONFIGMODE's busy
 *   bit, the revision in WCLOCKREV: NetBSD's lightreg.h and light.c.
 * - The fixed point: XSTARTI's integer lands in XSTART << 15 (the PROM's
 *   probe writes 0x12345678 and wants 0x033C0000 back: 12 bits, 0x678); the
 *   F registers carry 11 fraction bits (<< 4). MAME's light.cpp has found
 *   the same; the masks of the F and colour registers are its (compared).
 * - The command bits: NetBSD's (DRAW, BLOCK, LENGTH32, QUADMODE,
 *   XYCONTINUE, STOPONX, STOPONY, ENZPATTERN, LOGICSRC, ZOPAQUE, ZCONTINUE,
 *   the logic op in 31:28 with 3 the source) and how its console uses them:
 *   a block fill to (XEND, YEND) with STOPONX and STOPONY, a block copy
 *   from XYMOVE's offset (the source at the destination plus (dx, dy),
 *   rows from YSTART towards YEND, the software choosing the end that
 *   overlaps safely), glyphs a row per GO of ZPATTERN (MSB first; ZOPAQUE:
 *   COLORBACK where a bit is clear) with XYCONTINUE and STOPONX but not
 *   STOPONY, the next row's x back at XSTART. How the rest behaves is ours,
 *   each marked "(ours)" below; commands with bits this doesn't know are
 *   logged once.
 * - The VC1's configuration select codes 0-3 (registers, the XMAP mode
 *   table, its RAM, a test register): MAME's vc1.cpp (compared); the VC1's
 *   own registers are kept, not interpreted, until software is seen to
 *   need them.
 * - The Bt479: Brooktree's 1991 data book (its tables 1-5).
 */
#include <stdio.h>
#include <string.h>
#include "lg1.h"

/* Command bits (NetBSD's lightreg.h) */
#define CMD_DRAW        0x00000001u
#define CMD_BLOCK       0x00000008u
#define CMD_LENGTH32    0x00000010u
#define CMD_QUADMODE    0x00000020u
#define CMD_XYCONTINUE  0x00000080u
#define CMD_STOPONX     0x00000100u
#define CMD_STOPONY     0x00000200u
#define CMD_ENZPATTERN  0x00000400u
#define CMD_LOGICSRC    0x00080000u
#define CMD_ZOPAQUE     0x00800000u
#define CMD_ZCONTINUE   0x01000000u
#define CMD_KNOWN       (CMD_DRAW | CMD_BLOCK | CMD_LENGTH32 | CMD_QUADMODE | CMD_XYCONTINUE | CMD_STOPONX | \
                         CMD_STOPONY | CMD_ENZPATTERN | CMD_LOGICSRC | CMD_ZOPAQUE | CMD_ZCONTINUE | 0xF0000000u)

#define GO              0x800u
#define REVISION        1               /* LG1 (below 2: NetBSD's LIGHT_IS_LG1); which LG1 revision: ours */
#define XYWIN_RESET     0x08000800u

/* Unknown registers, logged once each by these bits */
enum { LOG_PAGE0, LOG_PAGE1, LOG_OUTSIDE, LOG_VC1, LOG_DAC, LOG_GOREAD, LOG_WINDOWS, LOG_LINE };

static void logf_(lg1_t *g, const char *fmt, unsigned a, unsigned b)
{
    if (g->log) {
        char text[160];
        snprintf(text, sizeof(text), fmt, a, b);
        g->log(g->ctx, text);
    }
}

static void note(lg1_t *g, int what, const char *fmt, unsigned a, unsigned b)
{
    if (!(g->logged_regs & (1u << what))) {
        g->logged_regs |= 1u << what;
        logf_(g, fmt, a, b);
    }
}

/* ---- The Bt479 ---- */

static uint16_t rgb565(const uint8_t c[3])
{
    return (uint16_t)((c[0] & 0xF8) << 8 | (c[1] & 0xFC) << 3 | c[2] >> 3);
}

static void dac_colour_done(lg1_t *g)
{
    if (g->dac_overlay) {
        int i = g->dac_addr & 15;
        memcpy(g->overlay[i], g->dac_rgb, 3);
        g->pal565[1024 + i] = rgb565(g->dac_rgb);
    } else {
        int i = ((g->dac_cr0 >> 4) & 3) << 8 | g->dac_addr;
        memcpy(g->palette[i], g->dac_rgb, 3);
        g->pal565[i] = rgb565(g->dac_rgb);
    }
    g->pal_ver++;
}

static void dac_colour_load(lg1_t *g)
{
    if (g->dac_overlay) {
        memcpy(g->dac_rgb, g->overlay[g->dac_addr & 15], 3);
    } else {
        memcpy(g->dac_rgb, g->palette[((g->dac_cr0 >> 4) & 3) << 8 | g->dac_addr], 3);
    }
}

/* A colour byte: 8 bits, or 6 (the low ones) unless CR11 selects 8 */
static uint8_t dac_in(const lg1_t *g, uint8_t v)
{
    return (g->dac_cr1 & 0x08) ? v : (uint8_t)((v & 0x3F) << 2 | (v & 0x3F) >> 4);
}

static uint8_t dac_out(const lg1_t *g, uint8_t v)
{
    return (g->dac_cr1 & 0x08) ? v : (uint8_t)(v >> 2);
}

static uint8_t *dac_control(lg1_t *g, uint8_t a)
{
    if (a < 0x80) {
        return &g->dac_window[a];
    }
    switch (a) {
    case 0x82: return &g->dac_cr0;
    case 0x83: return &g->dac_cr1;
    case 0x84: return &g->dac_flood[0];
    case 0x85: return &g->dac_flood[1];
    default: return NULL;
    }
}

static void dac_write(lg1_t *g, int rs, uint8_t v)
{
    switch (rs & 7) {
    case 0: case 3: case 4: case 7:                     /* the address: write or read, RAM or overlay mode */
        g->dac_addr = v;
        g->dac_step = 0;
        g->dac_overlay = rs >= 4;
        if (rs == 3 || rs == 7) {
            dac_colour_load(g);
        }
        break;
    case 1: case 5:                                     /* a colour byte: R, G, B */
        g->dac_overlay = rs == 5;
        g->dac_rgb[g->dac_step] = dac_in(g, v);
        if (++g->dac_step == 3) {
            g->dac_step = 0;
            dac_colour_done(g);
            g->dac_addr++;
        }
        break;
    case 2:
        g->dac_mask = v;
        g->pal_ver++;
        break;
    case 6: {
        uint8_t *r = dac_control(g, g->dac_addr);
        if (r) {
            *r = v;
            if (r == &g->dac_cr0 || r == &g->dac_cr1) {
                g->pal_ver++;
            }
            if (r == &g->dac_cr1 && (v & 0x01)) {
                note(g, LOG_WINDOWS, "LG1: the Bt479's window mode (command register 1 %02X) isn't drawn", v, 0);
            }
        }
        g->dac_addr++;
        break;
    }
    }
}

static uint8_t dac_read(lg1_t *g, int rs)
{
    switch (rs & 7) {
    case 0: case 3: case 4: case 7:
        return g->dac_addr;
    case 1: case 5: {
        uint8_t v = dac_out(g, g->dac_rgb[g->dac_step]);
        if (++g->dac_step == 3) {
            g->dac_step = 0;
            g->dac_addr++;
            dac_colour_load(g);
        }
        return v;
    }
    case 2:
        return g->dac_mask;
    default: {
        uint8_t *r = dac_control(g, g->dac_addr);
        g->dac_addr++;
        return r ? *r : 0;
    }
    }
}

/* ---- The VC1 (configuration select 0-6) ---- */

/* Its registers are bytes, a wider one high byte first; the bits each
 * keeps, from the PROM's register test (its widths at 0xBFC08B00: 0x00,
 * 0x20, 0x40, 0x42 16 bits, 0x22 and 0x28 11, 0x24 12, 0x26, 0x27, 0x44,
 * 0x60-0x62 8, 0x45 3): the high bytes masked, the rest whole
 */
static uint8_t vc1_mask(unsigned a)
{
    switch (a & 0x7F) {
    case 0x22: case 0x28: case 0x45: return 0x07;
    case 0x24: return 0x0F;
    default: return 0xFF;
    }
}

static void vc1_write(lg1_t *g, int sel, uint8_t v)
{
    switch (sel) {
    case 0: g->vc1_reg[g->vc1_addr & 0x7F] = v & vc1_mask(g->vc1_addr); g->vc1_addr++; break;
    case 1: g->vc1_xmap[g->vc1_addr++ & 0x3F] = v; break;
    case 2: g->vc1_ram[g->vc1_addr++ & (LG1_VC1_RAM - 1)] = v; break;     /* (counts on: ours) */
    case 4: g->vc1_addr = (uint16_t)((g->vc1_addr & 0xFF00) | v); break;
    case 5: g->vc1_addr = (uint16_t)((g->vc1_addr & 0x00FF) | v << 8); break;
    case 6:
        if ((v ^ g->vc1_sysctl) & 0x04) {
            g->pal_ver++;                               /* (the video on or off: every row changes) */
        }
        g->vc1_sysctl = v;
        break;
    default:
        note(g, LOG_VC1, "LG1: VC1 select %u written %02X (not emulated)", (unsigned)sel, v);
        break;
    }
}

static uint8_t vc1_read(lg1_t *g, int sel)
{
    switch (sel) {
    case 0: return g->vc1_reg[g->vc1_addr++ & 0x7F];
    case 1: return g->vc1_xmap[g->vc1_addr++ & 0x3F];
    case 2: return g->vc1_ram[g->vc1_addr++ & (LG1_VC1_RAM - 1)];
    case 3: return 0;                                   /* (the test register: ours) */
    case 4: return (uint8_t)g->vc1_addr;
    case 5: return (uint8_t)(g->vc1_addr >> 8);
    case 6: return g->vc1_sysctl;
    default:
        note(g, LOG_VC1, "LG1: VC1 select %u read (not emulated)", (unsigned)sel, 0);
        return 0;
    }
}

/* ---- REX: drawing ---- */

static inline int xstarti(const lg1_t *g) { return (int)((g->xstart >> 15) & 0xFFF); }
static inline int ystarti(const lg1_t *g) { return (int)((g->ystart >> 15) & 0xFFF); }
static inline int xendi(const lg1_t *g) { return (int)((g->xend >> 15) & 0xFFF); }
static inline int yendi(const lg1_t *g) { return (int)((g->yend >> 15) & 0xFFF); }

static inline uint8_t logic(int op, uint8_t s, uint8_t d)
{
    switch (op & 15) {                                  /* OpenGL's order (3: the source) */
    case 0: return 0;
    case 1: return s & d;
    case 2: return s & (uint8_t)~d;
    case 3: return s;
    case 4: return (uint8_t)~s & d;
    case 5: return d;
    case 6: return s ^ d;
    case 7: return s | d;
    case 8: return (uint8_t)~(s | d);
    case 9: return (uint8_t)~(s ^ d);
    case 10: return (uint8_t)~d;
    case 11: return s | (uint8_t)~d;
    case 12: return (uint8_t)~s;
    case 13: return (uint8_t)~s | d;
    case 14: return (uint8_t)~(s & d);
    default: return 0xFF;
    }
}

static void log_command(lg1_t *g, uint32_t c)
{
    for (int i = 0; i < g->seen_n; i++) {
        if (g->seen_cmd[i] == c) {
            return;
        }
    }
    if (g->seen_n < (int)(sizeof(g->seen_cmd) / sizeof(g->seen_cmd[0]))) {
        g->seen_cmd[g->seen_n++] = c;
        if (c & ~CMD_KNOWN) {
            logf_(g, "LG1: REX command %08X: bits %08X not known (drawn without them)", c, c & ~CMD_KNOWN);
        } else {
            logf_(g, "LG1: REX command %08X", c, 0);
        }
    }
}

/* One span at row y from x, to XEND (STOPONX) or 32 pixels (LENGTH32) or,
 * with neither, one pixel (ours); returns the x after it. Pixels outside
 * the 1024 x 1024 video RAM are dropped (ours)
 */
static int span(lg1_t *g, uint32_t c, int x, int y, int *pat_bit)
{
    int xe = xendi(g);
    int dx = (int16_t)(g->xymove >> 16), dy = (int16_t)g->xymove;
    int op = (int)(c >> 28);
    uint8_t mask = (uint8_t)g->rwmask, fg = (uint8_t)(g->color[0] >> 11), bg = (uint8_t)g->colorback;
    int n = 0, limit = (c & CMD_LENGTH32) ? 32 : (c & CMD_STOPONX) ? 4096 : 1;
    uint8_t *src = g->row;
    int count = 0;
    /* how many pixels: to XEND, or the limit */
    for (int xx = x; n < limit && (!(c & CMD_STOPONX) || xx <= xe) && xx < 4096; xx++, n++) {
        count++;
    }
    if ((c & CMD_LOGICSRC) && count) {                  /* the source row read first: overlaps either way (ours) */
        int sy = y + dy;
        for (int i = 0; i < count; i++) {
            int sx = x + i + dx;
            src[i] = sx >= 0 && sx < LG1_WIDTH && sy >= 0 && sy < LG1_VRAM_ROWS ? g->vram[sy * LG1_WIDTH + sx] : 0;
        }
    }
    bool touched = false;
    for (int i = 0; i < count; i++) {
        int xx = x + i;
        uint8_t s;
        bool write = true;
        if (c & CMD_ENZPATTERN) {
            bool on = (g->zpattern >> (31 - (*pat_bit & 31))) & 1;
            (*pat_bit)++;
            if (on) {
                s = fg;
            } else if (c & CMD_ZOPAQUE) {
                s = bg;
            } else {
                write = false;
                s = 0;
            }
        } else if (c & CMD_LOGICSRC) {
            s = src[i];
        } else {
            s = fg;
        }
        if (write && xx >= 0 && xx < LG1_WIDTH && y >= 0 && y < LG1_VRAM_ROWS) {
            uint8_t *p = &g->vram[y * LG1_WIDTH + xx];
            *p = (uint8_t)((*p & ~mask) | (logic(op, s, *p) & mask));
            touched = true;
            g->pixels++;
        }
    }
    if (touched && y < LG1_HEIGHT) {
        g->line_ver[y]++;
    }
    return x + count;
}

/* GO: the command in COMMAND */
static void rex_go(lg1_t *g)
{
    uint32_t c = g->command;
    if (!(c & CMD_DRAW)) {
        g->xcurr = xstarti(g);                          /* (a NOP: the position from XSTART, YSTART; NetBSD's
                                                           glyphs start with one) */
        g->ycurr = ystarti(g);
        return;
    }
    log_command(g, c);
    g->draws++;
    int x = (c & CMD_XYCONTINUE) ? g->xcurr : xstarti(g);
    int y = (c & CMD_XYCONTINUE) ? g->ycurr : ystarti(g);
    int ye = yendi(g);
    int ystep = ye >= ystarti(g) ? 1 : -1;              /* rows from YSTART towards YEND */
    int pat = 0;
    for (int rows = 0; rows < 4096; rows++) {
        if (!(c & CMD_ZCONTINUE)) {
            pat = 0;                                    /* (each span from the pattern's first bit: ours) */
        }
        x = span(g, c, x, y, &pat);
        bool row_done = !(c & CMD_STOPONX) || x > xendi(g);
        if (!(c & CMD_BLOCK) || !row_done) {
            break;                                      /* a span, or a row the pattern didn't finish */
        }
        x = xstarti(g);                                 /* the next row */
        if ((c & CMD_STOPONY) && y == ye) {
            y += ystep;
            break;
        }
        y += ystep;
        if (!(c & CMD_STOPONY)) {
            break;                                      /* one row a GO (glyphs: a ZPATTERN each) */
        }
    }
    g->xcurr = x;
    g->ycurr = y;
}

/* ---- REX: registers ---- */

/* A drawing register's value as written (the fixed-point ones converted) */
static void page0_write(lg1_t *g, uint32_t reg, uint32_t v)
{
    switch (reg) {
    case 0x00: g->command = v; break;
    case 0x04: g->aux1 = v & 0x3FF; break;
    case 0x08: g->xstate = v; break;
    case 0x0C: g->xstart = (v & 0xFFF) << 15; g->xcurr = (int)(v & 0xFFF); break;
    case 0x10: g->xstart = (v & 0x7FFFFF) << 4; g->xcurr = (int)((v >> 11) & 0xFFF); break;
    case 0x14: g->xstart = v & 0x7FFFFFF; g->xcurr = (int)((g->xstart >> 15) & 0xFFF); break;
    case 0x18: g->xend = (v & 0x7FFFFF) << 4; break;
    case 0x1C: g->ystart = (v & 0xFFF) << 15; g->ycurr = (int)(v & 0xFFF); break;
    case 0x20: g->ystart = (v & 0x7FFFFF) << 4; g->ycurr = (int)((v >> 11) & 0xFFF); break;
    case 0x24: g->ystart = v & 0x7FFFFFF; g->ycurr = (int)((g->ystart >> 15) & 0xFFF); break;
    case 0x28: g->yend = (v & 0x7FFFFF) << 4; break;
    case 0x2C: g->xsave = v & 0xFFF; break;
    case 0x30: g->minorslope = v; break;
    case 0x34: g->xymove = v; break;
    case 0x38: case 0x40: case 0x48: g->color[(reg - 0x38) >> 3] = (v & 0xFF) << 11; break;
    case 0x3C: case 0x44: case 0x4C: g->color[(reg - 0x3C) >> 3] = v & 0xFFFFF; break;
    case 0x50: case 0x54: case 0x58: g->slopecolor[(reg - 0x50) >> 2] = v; break;
    case 0x5C: g->colorback = v & 0xFF; break;
    case 0x60: g->zpattern = v; break;
    case 0x64: g->lspattern = v; break;
    case 0x68: g->lsmode = v & 0xFFFFF; break;
    case 0x6C: g->aweight = v; break;
    case 0x70: g->rwaux1 = v; break;
    case 0x74: g->rwaux2 = v; break;
    case 0x78: g->rwmask = v & 0xFFFF; break;
    case 0x7C: case 0x80: g->smask[(reg - 0x7C) >> 2] = v & 0x03FF03FF; break;
    case 0x84: g->xend = (v & 0xFFF) << 15; break;
    case 0x88: g->yend = (v & 0xFFF) << 15; break;
    default:
        note(g, LOG_PAGE0, "LG1: REX register %03X written %08X (none known there)", reg, v);
        break;
    }
}

static uint32_t page0_read(lg1_t *g, uint32_t reg)
{
    switch (reg) {
    case 0x00: return g->command;
    case 0x04: return g->aux1;
    case 0x08: return g->xstate;
    case 0x0C: return g->xstart >> 15;
    case 0x10: return g->xstart >> 4;
    case 0x14: return g->xstart;
    case 0x18: return g->xend >> 4;
    case 0x1C: return g->ystart >> 15;
    case 0x20: return g->ystart >> 4;
    case 0x24: return g->ystart;
    case 0x28: return g->yend >> 4;
    case 0x2C: return g->xsave;
    case 0x30: return g->minorslope;
    case 0x34: return g->xymove;
    case 0x38: case 0x40: case 0x48: return g->color[(reg - 0x38) >> 3] >> 11;
    case 0x3C: case 0x44: case 0x4C: return g->color[(reg - 0x3C) >> 3];
    case 0x50: case 0x54: case 0x58: return g->slopecolor[(reg - 0x50) >> 2];
    case 0x5C: return g->colorback;
    case 0x60: return g->zpattern;
    case 0x64: return g->lspattern;
    case 0x68: return g->lsmode;
    case 0x6C: return g->aweight;
    case 0x70: return g->rwaux1;
    case 0x74: return g->rwaux2;
    case 0x78: return g->rwmask;
    case 0x7C: case 0x80: return g->smask[(reg - 0x7C) >> 2];
    case 0x84: return g->xend >> 15;
    case 0x88: return g->yend >> 15;
    default:
        note(g, LOG_PAGE0, "LG1: REX register %03X read (none known there)", reg, 0);
        return 0;
    }
}

static uint32_t *page1_reg(lg1_t *g, uint32_t reg)
{
    if (reg >= 0x4790 && reg <= 0x47A4) {
        return &g->smask[2 + ((reg - 0x4790) >> 2)];
    }
    switch (reg) {
    case 0x47A8: return &g->aux2;
    case 0x47D8: return &g->diagvram;
    case 0x47DC: return &g->diagcid;
    case 0x47E4: return &g->wclock;
    case 0x47EC: return &g->configsel;
    case 0x47F4: return &g->togglectxt;
    case 0x47FC: return &g->xywin;
    default: return NULL;
    }
}

static void page1_write(lg1_t *g, uint32_t reg, uint32_t v, bool go)
{
    switch (reg) {
    case 0x47E8:                                        /* the DAC through the latch */
        if (go) {
            dac_write(g, (int)(g->configsel & 7), g->latch);
        } else {
            g->latch = (uint8_t)v;
        }
        return;
    case 0x47F0:                                        /* the VC1 through the latch */
        if (go) {
            vc1_write(g, (int)(g->configsel & 7), g->latch);
        } else {
            g->latch = (uint8_t)v;
        }
        return;
    case 0x47F8:
        return;                                         /* (CONFIGMODE: its busy bit is read only; ours) */
    default:
        break;
    }
    uint32_t *r = page1_reg(g, reg);
    if (!r) {
        note(g, LOG_PAGE1, "LG1: REX configuration register %04X written %08X (none known there)", reg, v);
        return;
    }
    *r = v;
    if (r == &g->xywin) {
        g->xywin &= 0x0FFF0FFF;
    } else if (r == &g->wclock) {
        g->wclock &= 0xFF;
    } else if (r == &g->configsel) {
        g->configsel &= 7;                              /* (three bits: the PROM's register test) */
    } else if (r >= &g->smask[2] && r <= &g->smask[7]) {
        *r &= 0x03FF03FF;
    }
}

static uint32_t page1_read(lg1_t *g, uint32_t reg, bool go)
{
    switch (reg) {
    case 0x47E8:
        if (go) {
            g->latch = dac_read(g, (int)(g->configsel & 7));
        }
        return g->latch;
    case 0x47F0:
        if (go) {
            g->latch = vc1_read(g, (int)(g->configsel & 7));
        }
        return g->latch;
    case 0x47E4:                                        /* the clock's byte; a GO read loads the board's
                                                           revision into it (NetBSD's rex_revision(), the PROM) */
        if (go) {
            g->wclock = REVISION;
        }
        return g->wclock;
    case 0x47F8:
        return 0;                                       /* CONFIGMODE: never busy (the work is done at once) */
    default:
        break;
    }
    uint32_t *r = page1_reg(g, reg);
    if (!r) {
        note(g, LOG_PAGE1, "LG1: REX configuration register %04X read (none known there)", reg, 0);
        return 0;
    }
    return *r;
}

/* ---- The bus ---- */

uint32_t lg1_read(lg1_t *g, uint32_t off, int size)
{
    bool go = (off & GO) != 0;
    uint32_t reg = (off & ~GO & 0x7FFF) & ~3u, w;
    if (reg < 0x100) {
        if (go) {
            if (reg == 0x00) {
                rex_go(g);
            } else {
                note(g, LOG_GOREAD, "LG1: a GO read of REX register %03X (no command started)", reg, 0);
            }
        }
        w = page0_read(g, reg);
    } else if (reg >= 0x4790 && reg < 0x4800) {
        w = page1_read(g, reg, go);
    } else {
        note(g, LOG_OUTSIDE, "LG1: read %04X: no register (reads 0)", off, 0);
        w = 0;
    }
    int sh = 8 * (4 - (int)(off & 3) - size);
    return (w >> (sh > 0 ? sh : 0)) & (size >= 4 ? 0xFFFFFFFFu : (1u << (8 * size)) - 1);
}

void lg1_write(lg1_t *g, uint32_t off, int size, uint32_t v)
{
    bool go = (off & GO) != 0;
    uint32_t reg = (off & ~GO & 0x7FFF) & ~3u;
    if (size < 4 && reg != 0x47E8 && reg != 0x47F0) {  /* (a narrower write: its lanes into the value: ours;
                                                           the latch takes the byte as written) */
        uint32_t old = reg < 0x100 ? page0_read(g, reg) : page1_read(g, reg, false);
        int sh = 8 * (4 - (int)(off & 3) - size);
        uint32_t m = ((1u << (8 * size)) - 1) << sh;
        v = (old & ~m) | ((v << sh) & m);
    }
    if (reg < 0x100) {
        page0_write(g, reg, v);
        if (go) {
            rex_go(g);
        }
    } else if (reg >= 0x4790 && reg < 0x4800) {
        page1_write(g, reg, v, go);
    } else {
        note(g, LOG_OUTSIDE, "LG1: write %04X: no register (%08X dropped)", off, v);
    }
}

/* ---- The machine's side ---- */

void lg1_reset(lg1_t *g)
{
    g->command = g->aux1 = g->xstate = g->xstart = g->ystart = g->xend = g->yend = g->xsave = 0;
    g->minorslope = g->xymove = g->colorback = g->zpattern = g->lspattern = g->lsmode = g->aweight = 0;
    memset(g->color, 0, sizeof(g->color));
    memset(g->slopecolor, 0, sizeof(g->slopecolor));
    memset(g->smask, 0, sizeof(g->smask));
    g->rwaux1 = g->rwaux2 = g->aux2 = g->diagvram = g->diagcid = g->wclock = g->configsel = g->togglectxt = 0;
    g->rwmask = 0xFFFF;                                 /* (all planes: ours; NetBSD's console never writes it) */
    g->xywin = XYWIN_RESET;
    g->xcurr = g->ycurr = 0;
    g->latch = 0;
    g->vc1_addr = 0;
    g->vc1_sysctl = 0;
    g->dac_addr = g->dac_step = 0;
    g->dac_overlay = false;
    g->dac_mask = 0xFF;                                 /* (the Bt479's registers aren't initialized: ours) */
    g->dac_cr0 = g->dac_cr1 = 0;
    g->pal_ver++;
}

void lg1_init(lg1_t *g, uint8_t *mem, void (*log)(void *ctx, const char *text), void *ctx)
{
    memset(g, 0, sizeof(*g));
    g->vram = mem;
    g->vc1_ram = mem + LG1_WIDTH * LG1_VRAM_ROWS;
    g->log = log;
    g->ctx = ctx;
    memset(mem, 0, LG1_MEM_BYTES);
    lg1_reset(g);
}

void lg1_vblank(lg1_t *g)
{
    g->frames++;
}

void lg1_render_line(const lg1_t *g, int y, uint16_t *dst)
{
    if (y < 0 || y >= LG1_HEIGHT || !lg1_video_on(g)) {
        memset(dst, 0, LG1_WIDTH * sizeof(uint16_t));
        return;
    }
    const uint8_t *p = &g->vram[y * LG1_WIDTH];
    uint8_t m = g->dac_mask;
    for (int x = 0; x < LG1_WIDTH; x++) {
        dst[x] = g->pal565[p[x] & m];                   /* (OL0-OL3 low: palette 0) */
    }
}

uint32_t lg1_signature(const lg1_t *g)
{
    return g->pixels * 2654435761u ^ g->pal_ver * 40503u ^ g->vc1_sysctl;
}

uint32_t lg1_line_key(const lg1_t *g, int y)
{
    return y >= 0 && y < LG1_HEIGHT ? g->line_ver[y] * 2654435761u ^ g->pal_ver : g->pal_ver;
}
