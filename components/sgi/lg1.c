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
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "lg1.h"

/* Command bits (NetBSD's lightreg.h) */
#define CMD_DRAW        0x00000001u
#define CMD_OPCODE      0x00000003u     /* (bits 1:0: 1 DRAW, 3 a read for the host: IRIX's lightInitInfo()) */
#define CMD_BLOCK       0x00000008u
#define CMD_LENGTH32    0x00000010u
#define CMD_QUADMODE    0x00000020u
#define CMD_XYCONTINUE  0x00000080u
#define CMD_STOPONX     0x00000100u
#define CMD_STOPONY     0x00000200u
#define CMD_ENZPATTERN  0x00000400u
#define CMD_ENLSPATTERN 0x00000800u     /* LSPATTERN as a pattern (REX3's place for it is after ENZPATTERN's
                                           too; the X server writes LSPATTERN with GO a row at a time: ours) */
#define CMD_LOGICSRC    0x00080000u
#define CMD_ZOPAQUE     0x00800000u
#define CMD_LSOPAQUE    0x00400000u     /* (beside ZOPAQUE: COLORBACK where LSPATTERN's bit is 0; ours) */
#define CMD_ZCONTINUE   0x01000000u
#define CMD_HOSTDATA    0x00200000u     /* the pixels from or to RWAUX1 (IRIX: see host_go()) */
#define CMD_KNOWN       (CMD_OPCODE | CMD_BLOCK | CMD_LENGTH32 | CMD_QUADMODE | CMD_XYCONTINUE | CMD_STOPONX | \
                         CMD_STOPONY | CMD_ENZPATTERN | CMD_ENLSPATTERN | CMD_LOGICSRC | CMD_ZOPAQUE | CMD_LSOPAQUE | \
                         CMD_ZCONTINUE | CMD_HOSTDATA | \
                         0xF0000000u)

/* The planes AUX2's top bits choose (IRIX's lightSetDestinationPlanes(),
 * its X server's rexClearOverlays(): 2 cleared with logic op 0) */
#define PLANES_COLOUR   1
#define PLANES_PUP      2
#define PLANES_CID      3

/* CONFIGMODE bits 7:4: nonzero names REX's revision (IRIX's lightInitInfo()
 * then takes it plus one; zero makes it tell revisions 0 and 1 apart by a
 * test of bit 16 not understood here). Ours: 1, a later REX */
#define REX_REV_FIELD   0x10u

#define GO              0x800u
#define REVISION        1               /* LG1 (below 2: NetBSD's LIGHT_IS_LG1); which LG1 revision: ours */
#define XYWIN_RESET     0x08000800u

/* Unknown registers, logged once each by these bits */
enum { LOG_PAGE0, LOG_PAGE1, LOG_OUTSIDE, LOG_VC1, LOG_DAC, LOG_GOREAD, LOG_WINDOWS, LOG_LINE, LOG_PLANES };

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

/* The cursor: 32 x 32, two planes of 32 rows of 4 bytes from its entry
 * pointer (registers 0x20-0x21; the X server's arrow fills plane 0,
 * outlines plane 1), at registers 0x22-0x23 (x) and 0x24-0x25 (y), shown
 * while system control bit 5 is set (NetBSD's CURSOR_ON). Its top left on
 * the screen is (x - 140, y - 39): ours, from the X server's pointer at the
 * screen's centre (651, 422 for an arrow whose tip is at 1, 1) and pushed
 * into the top left corner (139, 38)
 */
#define CURSOR_DX       140
#define CURSOR_DY       39

static inline int cursor_x(const lg1_t *g) { return (g->vc1_reg[0x22] << 8 | g->vc1_reg[0x23]) - CURSOR_DX; }
static inline int cursor_y(const lg1_t *g) { return (g->vc1_reg[0x24] << 8 | g->vc1_reg[0x25]) - CURSOR_DY; }
static inline bool cursor_on(const lg1_t *g) { return (g->vc1_sysctl & 0x20) != 0; }

static void rows_changed(lg1_t *g, int y0, int n)
{
    for (int y = y0 < 0 ? 0 : y0; y < y0 + n && y < LG1_HEIGHT; y++) {
        g->line_ver[y]++;
    }
}

/* The cursor's rows where it was and where it is now redrawn */
static void cursor_moved(lg1_t *g)
{
    g->cursor_ver++;
    if (g->cursor_shown_y != INT32_MIN) {
        rows_changed(g, g->cursor_shown_y, 32);
    }
    g->cursor_shown_y = cursor_on(g) ? cursor_y(g) : INT32_MIN;
    if (g->cursor_shown_y != INT32_MIN) {
        rows_changed(g, g->cursor_shown_y, 32);
    }
}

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
    case 0:
        g->vc1_reg[g->vc1_addr & 0x7F] = v & vc1_mask(g->vc1_addr);
        if ((g->vc1_addr & 0x7F) >= 0x20 && (g->vc1_addr & 0x7F) <= 0x25) {
            cursor_moved(g);
        }
        g->vc1_addr++;
        break;
    case 1: g->vc1_xmap[g->vc1_addr++ & 0x7F] = v; g->pal_ver++; break;
    case 2: {                                           /* (counts on: the PROM's tables) */
        unsigned a = g->vc1_addr++ & (LG1_VC1_RAM - 1);
        unsigned ep = (unsigned)(g->vc1_reg[0x20] << 8 | g->vc1_reg[0x21]);
        g->vc1_ram[a] = v;
        if (a - ep < 256) {
            cursor_moved(g);                            /* (its pattern) */
        } else {
            g->pal_ver++;                               /* (the display ID tables may have changed) */
        }
        break;
    }
    case 4: g->vc1_addr = (uint16_t)((g->vc1_addr & 0xFF00) | v); break;
    case 5: g->vc1_addr = (uint16_t)((g->vc1_addr & 0x00FF) | v << 8); break;
    case 6:
        if ((v ^ g->vc1_sysctl) & 0x0C) {
            g->pal_ver++;                               /* (the video or the display IDs on or off: every row) */
        }
        g->vc1_sysctl = v;
        cursor_moved(g);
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
    case 1: return g->vc1_xmap[g->vc1_addr++ & 0x7F];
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

/* The planes being drawn (AUX2's top bits): a pixel's value there and its
 * write; -1 for planes this board hasn't (logged, nothing drawn)
 */
static int planes(lg1_t *g)
{
    int p = (int)(g->aux2 >> 29);
    if (p != PLANES_COLOUR && p != PLANES_PUP && p != PLANES_CID) {
        note(g, LOG_PLANES, "LG1: AUX2 chooses planes %u (not known: nothing drawn)", (unsigned)p, 0);
        return -1;
    }
    return p;
}

static inline uint8_t pixel_get(const lg1_t *g, int p, int x, int y)
{
    if (x < 0 || x >= LG1_WIDTH || y < 0 || y >= LG1_VRAM_ROWS) {
        return 0;
    }
    int i = y * LG1_WIDTH + x;
    return p == PLANES_COLOUR ? g->vram[i] : p == PLANES_PUP ? (g->aux[i] & 3) : (g->aux[i] >> 2) & 3;
}

/* A pixel through the logic op and the write mask (XSTATE's bits 23:16;
 * the pop-up and clip ID planes their low two); false if outside
 */
static inline bool pixel_put(lg1_t *g, int p, int x, int y, uint8_t s, int op)
{
    if (x < 0 || x >= LG1_WIDTH || y < 0 || y >= LG1_VRAM_ROWS) {
        return false;
    }
    int i = y * LG1_WIDTH + x;
    uint8_t mask = (uint8_t)(g->xstate >> 16);
    if (p == PLANES_COLOUR) {
        uint8_t *q = &g->vram[i];
        *q = (uint8_t)((*q & ~mask) | (logic(op, s, *q) & mask));
    } else {
        int sh = p == PLANES_PUP ? 0 : 2;
        uint8_t d = (g->aux[i] >> sh) & 3, v = logic(op, s, d) & mask & 3;
        g->aux[i] = (uint8_t)((g->aux[i] & ~((mask & 3) << sh)) | v << sh);
    }
    g->pixels++;
    return true;
}

/* The drawing position: XSTART and YSTART are the current pixel (their
 * integer parts), XSAVE the x a block's next row starts at (set with
 * XSTART: ours, from IRIX's context switch, which saves and restores
 * XSTART, YSTART and XSAVE around a GO's work)
 */
static inline int cur_x(const lg1_t *g) { return (int)((g->xstart >> 15) & 0xFFF); }
static inline int cur_y(const lg1_t *g) { return (int)((g->ystart >> 15) & 0xFFF); }
static inline void set_cur(lg1_t *g, int x, int y)
{
    g->xstart = ((uint32_t)x & 0xFFF) << 15;
    g->ystart = ((uint32_t)y & 0xFFF) << 15;
}

/* The logic op: the command's bits 31:28, or with those 0 XSTATE's bits
 * 27:24 (IRIX's X server puts GC's alu there with command 0x329: its fills,
 * its overlay clears; the PROM uses 3 in the command); ours, from those
 */
static inline int logic_op(const lg1_t *g, uint32_t c)
{
    return (c >> 28) ? (int)(c >> 28) : (int)((g->xstate >> 24) & 15);
}

/* Which way a row goes: from XSAVE (its start) towards XEND when it stops
 * there (STOPONX, a block), so leftwards when XEND is left of it, else
 * rightwards. IRIX's X server copies to the right that way: its tile fills
 * double a 16 x 16 tile with copies such as XSTARTI 229 to XENDI 214 from
 * 16 to the left (rexTileRects()), the icon views' and labels' background.
 * As y goes from YSTART towards YEND; ours, from that (REX3's blocks run
 * the same way)
 */
static inline int x_dir(const lg1_t *g, uint32_t c)
{
    return (c & (CMD_STOPONX | CMD_BLOCK)) && (int)(g->xsave & 0xFFF) > xendi(g) ? -1 : 1;
}

static inline bool past_xend(const lg1_t *g, int x, int xdir)
{
    return xdir > 0 ? x > xendi(g) : x < xendi(g);
}

/* One span at row y from x: to XEND (STOPONX, and in a block never past
 * it), or 32 pixels (LENGTH32), or the host's word (HOSTDATA: RWAUX1's
 * four bytes, MSB first, with QUADMODE, its low byte without; with STOPONX
 * the word repeats to XEND: the X server's patterned fills), or one pixel
 * (ours), in the row's direction (x_dir()). Returns the x after it. Pixels
 * outside the 1024 x 1024 video RAM are dropped (ours)
 */
static int span(lg1_t *g, uint32_t c, int x, int y, int *pat_bit)
{
    int p = planes(g);
    int xdir = x_dir(g, c);
    int dx = (int16_t)(g->xymove >> 16), dy = (int16_t)g->xymove;
    int op = logic_op(g, c);
    uint8_t fg = (uint8_t)(g->color[0] >> 11), bg = (uint8_t)g->colorback;
    int limit = (c & CMD_LENGTH32) ? 32 : (c & CMD_STOPONX) ? 4096 : (c & CMD_HOSTDATA) && (c & CMD_QUADMODE) ? 4 : 1;
    bool to_end = (c & CMD_STOPONX) || (c & CMD_BLOCK);
    uint8_t *src = g->row;
    int count = 0;
    for (int xx = x; count < limit && (!to_end || !past_xend(g, xx, xdir)) && xx >= 0 && xx < 4096; xx += xdir) {
        count++;
    }
    if (p < 0) {
        return x + xdir * count;
    }
    if ((c & CMD_LOGICSRC) && count) {                  /* the source row read first: overlaps either way (ours) */
        for (int i = 0; i < count; i++) {
            src[i] = pixel_get(g, p, x + xdir * i + dx, y + dy);
        }
    }
    bool touched = false;
    for (int i = 0; i < count; i++) {
        uint8_t s;
        bool write = true;
        if (c & CMD_HOSTDATA) {
            s = (c & CMD_QUADMODE) ? (uint8_t)(g->rwaux1 >> (24 - 8 * (i & 3))) : (uint8_t)g->rwaux1;
        } else if (c & (CMD_ENZPATTERN | CMD_ENLSPATTERN)) {
            /* the patterns MSB first: ZPATTERN's 32 bits, LSPATTERN's LSMODE
               length (19:16: 17-32, as REX3's); a clear bit COLORBACK when
               opaque, else nothing */
            int len = (int)((g->lsmode >> 16) & 15) + 17;
            bool zon = !(c & CMD_ENZPATTERN) || ((g->zpattern >> (31 - (*pat_bit & 31))) & 1);
            bool lon = !(c & CMD_ENLSPATTERN) || ((g->lspattern >> (31 - (*pat_bit % len))) & 1);
            (*pat_bit)++;
            if (zon && lon) {
                s = fg;
            } else if ((!zon && (c & CMD_ZOPAQUE)) || (zon && !lon && (c & CMD_LSOPAQUE))) {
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
        if (write) {
            touched |= pixel_put(g, p, x + xdir * i, y, s, op);
        }
    }
    if (touched && y >= 0 && y < LG1_HEIGHT) {
        g->line_ver[y]++;
    }
    return x + xdir * count;
}

/* A block's next row when this one is done (x past XEND): x back to
 * XSAVE, y a step towards YEND; true if the block is over (STOPONY, the
 * row at YEND done)
 */
static bool next_row(lg1_t *g, uint32_t c, int *x, int *y, int ystep)
{
    bool last = (c & CMD_STOPONY) && *y == yendi(g);
    *x = (int)(g->xsave & 0xFFF);
    *y += ystep;
    return last;
}

/* GO: the command in COMMAND. It starts at XSAVE (the last XSTART
 * written), or with XYCONTINUE where the last one stopped; rows go from y
 * towards YEND. A block with STOPONY does all its rows in one GO unless
 * each span takes the host's data (ZPATTERN, RWAUX1: a span a GO)
 */
static void rex_go(lg1_t *g)
{
    uint32_t c = g->command;
    if ((c & CMD_OPCODE) != CMD_DRAW) {
        return;                                         /* (a NOP) */
    }
    log_command(g, c);
    g->draws++;
    int x = (c & CMD_XYCONTINUE) ? cur_x(g) : (int)(g->xsave & 0xFFF);
    int y = cur_y(g);
    int ystep = yendi(g) >= y ? 1 : -1;
    int pat = 0;
    for (int rows = 0; rows < 4096; rows++) {
        if (!(c & CMD_ZCONTINUE)) {
            pat = 0;                                    /* (each span from the pattern's first bit: ours) */
        }
        x = span(g, c, x, y, &pat);
        if (!(c & CMD_BLOCK) || !past_xend(g, x, x_dir(g, c))) {
            break;                                      /* a span, or a row the pattern or the host's word
                                                           didn't finish */
        }
        if (next_row(g, c, &x, &y, ystep) || !(c & CMD_STOPONY) ||
            (c & (CMD_HOSTDATA | CMD_ENZPATTERN | CMD_ENLSPATTERN))) {
            break;                                      /* one row a GO (glyphs: a ZPATTERN each; the host's
                                                           pixels: a word each) */
        }
    }
    set_cur(g, x, y);
}

/* A GO read of RWAUX1 with the read opcode (3): the next four pixels for
 * the host. IRIX's lightInitInfo() reads twice and takes the second: a
 * read gives the word the read before it fetched (ours: a pipeline of one,
 * from that)
 */
static uint32_t host_read(lg1_t *g)
{
    uint32_t c = g->command, prev = g->readback, w = 0;
    int p = planes(g);
    int n = (c & CMD_QUADMODE) ? 4 : 1;
    int x = cur_x(g), y = cur_y(g);
    for (int i = 0; i < n; i++) {
        uint8_t v = p < 0 ? 0 : pixel_get(g, p, x + i, y);
        w = n == 4 ? w | (uint32_t)v << (24 - 8 * i) : v;
    }
    g->readback = w;
    x += n;
    if (((c & CMD_STOPONX) || (c & CMD_BLOCK)) && x > xendi(g)) {
        next_row(g, c, &x, &y, yendi(g) >= y ? 1 : -1);
    }
    set_cur(g, x, y);
    return prev;
}

/* ---- REX: registers ---- */

/* A drawing register's value as written (the fixed-point ones converted) */
static void page0_write(lg1_t *g, uint32_t reg, uint32_t v)
{
    switch (reg) {
    case 0x00: g->command = v; break;
    case 0x04: g->aux1 = v & 0x3FF; break;
    case 0x08:                                          /* (7:0 the colour index too, 23:16 the write mask,
                                                           27:24 the logic op: the X server's use) */
        g->xstate = v;
        g->color[0] = (v & 0xFF) << 11;
        break;
    case 0x0C: g->xstart = (v & 0xFFF) << 15; g->xsave = v & 0xFFF; break;
    case 0x10: g->xstart = (v & 0x7FFFFF) << 4; g->xsave = (v >> 11) & 0xFFF; break;
    case 0x14: g->xstart = v & 0x7FFFFFF; g->xsave = (g->xstart >> 15) & 0xFFF; break;
    case 0x18: g->xend = (v & 0x7FFFFF) << 4; break;
    case 0x1C: g->ystart = (v & 0xFFF) << 15; break;
    case 0x20: g->ystart = (v & 0x7FFFFF) << 4; break;
    case 0x24: g->ystart = v & 0x7FFFFFF; break;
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
        return REX_REV_FIELD;                           /* CONFIGMODE: never busy (the work is done at once);
                                                           bits 7:4 the revision */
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
        if (go && reg == 0x70 && (g->command & CMD_OPCODE) == CMD_OPCODE) {
            w = host_read(g);                           /* the host's pixels */
        } else {
            if (go) {
                if (reg == 0x00) {
                    rex_go(g);
                } else {
                    note(g, LOG_GOREAD, "LG1: a GO read of REX register %03X (no command started)", reg, 0);
                }
            }
            w = page0_read(g, reg);
        }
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
    g->rwaux1 = g->rwaux2 = g->diagvram = g->diagcid = g->wclock = g->configsel = g->togglectxt = 0;
    g->aux2 = PLANES_COLOUR << 29;                      /* (the colour planes: what the PROM writes first; ours) */
    g->readback = 0;
    g->rwmask = 0;                                      /* (not a write mask: IRIX keeps it 0; what it is isn't known) */
    g->xywin = XYWIN_RESET;
    g->xstate = 0xFF0000;                               /* (all planes written: ours; the PROM sets 0x03FF0000) */
    g->latch = 0;
    g->vc1_addr = 0;
    g->vc1_sysctl = 0;
    g->cursor_shown_y = INT32_MIN;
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
    g->aux = mem + LG1_WIDTH * LG1_VRAM_ROWS;
    g->vc1_ram = mem + 2 * LG1_WIDTH * LG1_VRAM_ROWS;
    g->log = log;
    g->ctx = ctx;
    memset(mem, 0, LG1_MEM_BYTES);
    lg1_reset(g);
}

void lg1_vblank(lg1_t *g)
{
    g->frames++;
}

/* The display IDs along a row (the VC1, as IRIX's X server uses it; the
 * format VC2's [VC2 3.4.3] but byte-addressed and counted): a frame table
 * at the DID entry pointer (registers 0x40-0x41) of 16-bit pointers, one a
 * row; a row's table a 16-bit count, then that many (x << 5 | DID) records
 * in x's order, each DID from its x on. A DID's XMAP mode entry (two bytes)
 * gives the colour map: bits 3:2 of its low byte the Bt479's palette
 * segment (OL3, OL2 in its normal mode: the X server loads its default map
 * into segment 1 and gives the screen DID 4, 0x0304; the PROM's 0x0300 and
 * segment 0). Returns the runs: their x starts and segments; without DIDs
 * (system control bit 3 clear: ours) one run of segment 0
 */
static int did_runs(const lg1_t *g, int y, int *xs, int *segs, int max)
{
    xs[0] = 0;
    segs[0] = 0;
    if (!(g->vc1_sysctl & 0x08)) {
        return 1;
    }
    const uint8_t *r = g->vc1_ram;
    unsigned ep = (unsigned)(g->vc1_reg[0x40] << 8 | g->vc1_reg[0x41]);
    unsigned line = (ep + 2u * (unsigned)y) & (LG1_VC1_RAM - 2);
    unsigned p = (unsigned)(r[line] << 8 | r[line + 1]) & (LG1_VC1_RAM - 1);
    int count = r[p] << 8 | r[(p + 1) & (LG1_VC1_RAM - 1)];
    int n = 0;
    for (int i = 0; i < count && n < max; i++) {
        unsigned q = (p + 2 + 2u * (unsigned)i) & (LG1_VC1_RAM - 2);
        int rec = r[q] << 8 | r[q + 1], x = rec >> 5, did = rec & 31;
        if (x >= 2047) {
            break;
        }
        int seg = (g->vc1_xmap[2 * did + 1] >> 2) & 3;
        if (n && x <= xs[n - 1]) {
            segs[n - 1] = seg;                          /* (a record at the same x replaces the last) */
            continue;
        }
        xs[n] = x;
        segs[n++] = seg;
    }
    if (!n) {
        xs[0] = 0;
        segs[0] = 0;
        return 1;
    }
    xs[0] = 0;                                          /* ("the first X location must be 0") */
    return n;
}

void lg1_render_line(const lg1_t *g, int y, uint16_t *dst)
{
    if (y < 0 || y >= LG1_HEIGHT || !lg1_video_on(g)) {
        memset(dst, 0, LG1_WIDTH * sizeof(uint16_t));
        return;
    }
    /* the colour planes through the display IDs' segments; the pop-up
       planes (p, nonzero) and the cursor (c) as palette segment 3's
       0x10 | p and 0x20 | c: where the X server keeps the pop-up menus'
       colours and the cursor's (red 0x21, white 0x22 for its arrow), never
       touching the Bt479's overlay colours (ours, from that) */
    const uint8_t *p = &g->vram[y * LG1_WIDTH], *o = &g->aux[y * LG1_WIDTH];
    const uint16_t *seg3 = &g->pal565[0x300];
    uint8_t m = g->dac_mask;
    int xs[32], segs[32];
    int n = did_runs(g, y, xs, segs, 32);
    for (int k = 0; k < n; k++) {
        int x1 = k + 1 < n ? xs[k + 1] : LG1_WIDTH;
        const uint16_t *pal = &g->pal565[segs[k] << 8];
        for (int x = xs[k]; x < x1 && x < LG1_WIDTH; x++) {
            uint8_t pup = o[x] & 3;
            dst[x] = pup ? seg3[0x10 | pup] : pal[p[x] & m];
        }
    }
    if (cursor_on(g)) {
        int cy = y - cursor_y(g), cx0 = cursor_x(g);
        if (cy >= 0 && cy < 32) {
            unsigned ep = (unsigned)(g->vc1_reg[0x20] << 8 | g->vc1_reg[0x21]);
            const uint8_t *r = g->vc1_ram;
            uint32_t p0 = 0, p1 = 0;
            for (int i = 0; i < 4; i++) {
                p0 = p0 << 8 | r[(ep + 4u * (unsigned)cy + (unsigned)i) & (LG1_VC1_RAM - 1)];
                p1 = p1 << 8 | r[(ep + 128u + 4u * (unsigned)cy + (unsigned)i) & (LG1_VC1_RAM - 1)];
            }
            for (int i = 0; i < 32; i++) {
                int c = (int)((p0 >> (31 - i)) & 1) | (int)((p1 >> (31 - i)) & 1) << 1;
                int x = cx0 + i;
                if (c && x >= 0 && x < LG1_WIDTH) {
                    dst[x] = seg3[0x20 | c];
                }
            }
        }
    }
}

/* The picture's signature: what's drawn, the palette, system control and
 * the cursor (the runtimes redraw only when it changes: without the cursor
 * the pointer moved on the screen only when something else was drawn)
 */
uint32_t lg1_signature(const lg1_t *g)
{
    return g->pixels * 2654435761u ^ g->pal_ver * 40503u ^ g->vc1_sysctl ^ g->cursor_ver * 0x9E3779B9u;
}

uint32_t lg1_line_key(const lg1_t *g, int y)
{
    return y >= 0 && y < LG1_HEIGHT ? g->line_ver[y] * 2654435761u ^ g->pal_ver : g->pal_ver;
}
