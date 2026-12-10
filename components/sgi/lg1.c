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
 *   STOPONY, the next row's x back at XSTART.
 * - The rest of the command bits, AUX1's and AUX2's and XSTATE's top four
 *   by name and place: IRIX 5.3's own sys/lg1hw.h (in its development
 *   headers); the opcodes in bits 2:0 the same. What they do: from how
 *   IRIX's GL (libgl.so for IP12LG1: its lines, polygons, shading, double
 *   buffers), its X server (lg1.so) and kernel driver (lg1.a: the windows'
 *   clipping) drive them, read with llvm-objdump and traced on the emulator
 *   (docs/hardware.md). How the rest behaves is ours, each marked "(ours)"
 *   below; commands with bits this doesn't emulate are logged once.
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

/* Command bits (sys/lg1hw.h) */
#define CMD_OPCODE      0x00000007u     /* 0 NOP, 1 DRAW, 2 LSPATSAVE, 3 LDPIXEL (a read for the host), 4 and 5 an
                                           antialiased line's top and bottom, 6 an antialiased point, 7 NOP */
#define OP_DRAW         1
#define OP_LSPATSAVE    2
#define OP_LDPIXEL      3
#define OP_ANTITOP      4
#define OP_ANTIAUX      6
#define CMD_BLOCK       0x00000008u
#define CMD_LENGTH32    0x00000010u
#define CMD_QUADMODE    0x00000020u
#define CMD_XMAJOR      0x00000040u     /* a line stepping in x (with STOPONX); STOPONY alone: in y */
#define CMD_XYCONTINUE  0x00000080u
#define CMD_STOPONX     0x00000100u
#define CMD_STOPONY     0x00000200u
#define CMD_ENZPATTERN  0x00000400u
#define CMD_ENLSPATTERN 0x00000800u     /* the line stipple (the X server also writes LSPATTERN with GO a row
                                           at a time) */
#define CMD_LSADVLAST   0x00001000u
#define CMD_LSCONTINUE  0x00002000u     /* the stipple on from where the last command left it */
#define CMD_RGBMODE     0x00004000u     /* RGBMODECMD: the colour from the red, green and blue registers */
#define CMD_DITHER      0x00008000u
#define CMD_COLORCOMP   0x00010000u     /* a pixel written only if it compares with what's there as AUX1's
                                           COLORCOMPLT/EQ/GT allow (see pixel_put()) */
#define CMD_SHADE       0x00020000u     /* the colours stepped by the slopes each pixel */
#define CMD_INITFRAC    0x00040000u     /* a line's start at AUX1's fraction, not the one written (see line()) */
#define CMD_LOGICSRC    0x00080000u
#define CMD_SHADECONTINUE 0x00100000u   /* the colours on from where the last command left them */
#define CMD_COLORAUX    0x00200000u     /* the pixels from or to RWAUX1 (see span() and host_read()) */
#define CMD_LSOPAQUE    0x00400000u     /* COLORBACK where the stipple's bit is 0 */
#define CMD_ZOPAQUE     0x00800000u
#define CMD_ZCONTINUE   0x01000000u
#define CMD_LRQPOLY     0x02000000u     /* GL's polygon spans (see span()) */
/* Not emulated (logged once): LSADVLAST (the stipple advanced on a line's
 * last pixel; no command seen with it) */
#define CMD_IGNORED     (CMD_LSADVLAST)
#define CMD_UNKNOWN     0x0C000000u

/* XSTATE's top four bits: command bits as the X server sets them there
 * ("remapping for X": its tile copies 0x23FF0000, its host fills 0x13FF0000) */
#define XSTATE_COLORAUX 0x10000000u
#define XSTATE_LOGICSRC 0x20000000u
#define XSTATE_LSOPAQUE 0x40000000u
#define XSTATE_ZOPAQUE  0x80000000u

/* AUX1 (sys/lg1hw.h; the kernel's lightAux1Register() sets the buffers:
 * DBLSRC for reading the front, DBLDST0 drawing the front, DBLDST1 the
 * back) */
#define AUX1_FRACTION   0x003u          /* FRACTION1:FRACTION0, INITFRAC's start fraction (see line()) */
#define AUX1_DBLDST0    0x004u
#define AUX1_DBLDST1    0x008u
#define AUX1_DBLSRC     0x010u
#define AUX1_DOUBLEBUF  0x020u
#define AUX1_COMPARE    0x1C0u          /* COLORCOMPLT, EQ, GT: bits 6-8 (see pixel_put()) */

/* The planes AUX2's top bits choose (IRIX's lightSetDestinationPlanes(),
 * its X server's rexClearOverlays(): 2 cleared with logic op 0); 0 none */
#define PLANES_NONE     0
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
enum { LOG_PAGE0, LOG_PAGE1, LOG_OUTSIDE, LOG_VC1, LOG_DAC, LOG_GOREAD, LOG_WINDOWS, LOG_LINE, LOG_PLANES, LOG_ODDXMAP,
       LOG_RGBCOMP };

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
    case 1: {
        /* The mode table: 0x00-0x3F the even XMAP's (even pixels), 0x40-0x7F
           the odd one's (sys/lg1hw.h's MODE_REG_n_E and _O). The kernel's
           buffer swaps write only the even entries, the X server the same
           value into both: one table shown for every pixel (ours, from
           that: a write of the even bank reaches the odd pixels too); an odd
           entry written apart from its even one is logged */
        unsigned a = g->vc1_addr++ & 0x7F;
        g->vc1_xmap[a] = v;
        g->vc1_pending = v;
        g->pal_ver++;
        if (a >= 0x40 && g->vc1_xmap[a - 0x40] != v) {
            note(g, LOG_ODDXMAP, "LG1: the odd XMAP's entry %02X written %02X, the even one's differs (shown: the even one)",
                 a, v);
        }
        break;
    }
    case 2: {                                           /* (counts on: the PROM's tables) */
        unsigned a = g->vc1_addr++ & (LG1_VC1_RAM - 1);
        g->vc1_pending = v;
        g->vc1_ram_ver++;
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
    case 0:
        if ((g->vc1_addr & 0xFF) == 0x80) {
            /* the byte written last through the mode table or the RAM:
               IRIX's lightPositionCursor(), interrupting the X server
               between an entry's two bytes, reads it here and writes it
               again before putting the address back (ours, from that: the
               VC1 holds a pair's first byte until its second comes) */
            g->vc1_addr++;
            return g->vc1_pending;
        }
        return g->vc1_reg[g->vc1_addr++ & 0x7F];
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
        if (c & (CMD_IGNORED | CMD_UNKNOWN)) {
            logf_(g, "LG1: REX command %08X: bits %08X not emulated (drawn without them)", c,
                  c & (CMD_IGNORED | CMD_UNKNOWN));
        } else {
            logf_(g, "LG1: REX command %08X", c, 0);
        }
    }
}

/* The planes being drawn (AUX2's top bits): -1 for planes this board
 * hasn't (logged, nothing drawn); 0 none (nothing drawn)
 */
static int planes(lg1_t *g)
{
    int p = (int)(g->aux2 >> 29);
    if (p > PLANES_CID) {
        note(g, LOG_PLANES, "LG1: AUX2 chooses planes %u (not known: nothing drawn)", (unsigned)p, 0);
        return -1;
    }
    return p;
}

/* The logic op: the command's bits 31:28, or with those 0 XSTATE's bits
 * 27:24 (IRIX's X server puts GC's alu there with command 0x329: its fills,
 * its overlay clears; the PROM and GL use 3 in the command); ours, from those
 */
static inline int logic_op(const lg1_t *g, uint32_t c)
{
    return (c >> 28) ? (int)(c >> 28) : (int)((g->xstate >> 24) & 15);
}

/* A slope register: sign and magnitude, the magnitude in bits 22:0 (GL
 * writes a float plus 256.0 to MINORSLOPE, plus 4096.0 to the colour
 * slopes, its sign the slope's: the low bits carry it in fixed point)
 */
static inline int32_t slope_of(uint32_t v)
{
    int32_t m = (int32_t)(v & 0x7FFFFF);
    return (v & 0x80000000u) ? -m : m;
}

/* What one command draws with, worked out as it starts */
typedef struct {
    uint32_t c;                 /* the command, XSTATE's command bits in */
    int p, op;                  /* the planes, the logic op */
    uint8_t wmask;              /* the write mask */
    int xoff, yoff;             /* XYWIN */
    uint32_t aux2;              /* the screen masks and their clip ID matches */
    bool db;                    /* the colour planes as two 4-bit buffers (AUX1's DOUBLEBUF) */
    uint8_t db_dst;             /* their nibbles written: bit 0 the low one, bit 1 the high one */
    int db_src;                 /* the nibble read (its shift: 0 or 4) */
    unsigned comp;              /* the colour compare (COLORCOMP): AUX1's bits 8:6 (bit 0 written where the source is
                                   less than the pixel there, 1 equal, 2 greater); 7 without it */
    int32_t slope[3];           /* the colour slopes (11 fraction bits, as the colours) */
    int row;                    /* the screen row being written (its line key bumped as the drawing leaves
                                   it, and at the end: after its pixels, for the presenter) */
} draw_t;

static void setup(lg1_t *g, draw_t *d, uint32_t c)
{
    c |= ((g->xstate & XSTATE_COLORAUX) ? CMD_COLORAUX : 0) | ((g->xstate & XSTATE_LOGICSRC) ? CMD_LOGICSRC : 0) |
         ((g->xstate & XSTATE_LSOPAQUE) ? CMD_LSOPAQUE : 0) | ((g->xstate & XSTATE_ZOPAQUE) ? CMD_ZOPAQUE : 0);
    d->c = c;
    d->p = planes(g);
    d->op = logic_op(g, c);
    /* the write mask: XSTATE's bits 23:16 (the X server's: its plane
       masks, RWMASK 0 in its contexts) or RWMASK's low byte (GL writes 0xFF
       there; the kernel restores it per context); ours, either */
    d->wmask = (uint8_t)(g->xstate >> 16) | (uint8_t)g->rwmask;
    d->xoff = (int)(g->xywin >> 16) & 0xFFF;
    d->yoff = (int)g->xywin & 0xFFF;
    d->aux2 = g->aux2;
    d->db = (g->aux1 & AUX1_DOUBLEBUF) && d->p == PLANES_COLOUR;
    d->db_dst = (uint8_t)(((g->aux1 & AUX1_DBLDST0) ? 1 : 0) | ((g->aux1 & AUX1_DBLDST1) ? 2 : 0));
    d->db_src = (g->aux1 & AUX1_DBLSRC) ? 4 : 0;
    d->comp = 7;
    if (c & CMD_COLORCOMP) {
        if (c & CMD_RGBMODE) {
            note(g, LOG_RGBCOMP, "LG1: REX's colour compare in RGB mode (not known: written as without it)", 0, 0);
        } else {
            d->comp = (g->aux1 & AUX1_COMPARE) >> 6;
        }
    }
    d->row = -1;
    for (int k = 0; k < 3; k++) {
        d->slope[k] = slope_of(g->slopecolor[k]);
        if (!(c & CMD_SHADECONTINUE)) {
            g->cur_color[k] = (int32_t)g->color[k];
        }
    }
    if (!(c & CMD_LSCONTINUE)) {
        g->ls_bit = g->ls_saved_bit;
        g->ls_cnt = g->ls_saved_cnt;
    }
}

/* Drawing coordinates to the screen's: plus XYWIN less 2048, in 12 bits.
 * The X server and the PROM draw at screen positions with XYWIN 0x08000800
 * (its value at reset); GL at its window's position plus 2048 with XYWIN
 * the window's origin on the screen (the kernel's lightValidateClip()):
 * buttonfly's spans at x 2242 with XYWIN 0x01C9009E. False outside the
 * video RAM
 */
static inline bool to_screen(const draw_t *d, int x, int y, int *sx, int *sy)
{
    *sx = ((x + d->xoff) & 0xFFF) - 2048;
    *sy = ((y + d->yoff) & 0xFFF) - 2048;
    return (unsigned)*sx < LG1_WIDTH && (unsigned)*sy < LG1_VRAM_ROWS;
}

/* The screen masks (AUX2 bits 3:0 enable SMASK1-4's rectangles, bits 7:4
 * each one's inside, bits 23:8 four bits each: the clip ID values each
 * passes; sys/lg1hw.h). Each rectangle right << 16 | left, bottom << 16 |
 * top, compared in 11 bits: the X server's own (its clipped lines, AUX2
 * 0x20000F11) carry its 2048, the kernel's for a GL window (AUX2
 * 0x20000FF1, or planes | 0xF1 | (1 << its clip ID) << 8 with clip IDs)
 * don't. A pixel passes the first mask if it's enabled, and one of the
 * other three if any is (ours: the kernel puts the GL window's screen mask
 * in the first, its clip rectangles in the rest)
 */
static bool masks_pass(const lg1_t *g, const draw_t *d, int sx, int sy)
{
    unsigned en = d->aux2 & 15;
    if (!en) {
        return true;
    }
    int cid = (g->aux[sy * LG1_WIDTH + sx] >> 2) & 3;
    bool any = false, passed = false;
    for (int n = 0; n < 4; n++) {
        if (!(en & (1u << n))) {
            continue;
        }
        uint32_t mx = g->smask[2 * n], my = g->smask[2 * n + 1];
        int x = sx & 0x7FF, y = sy & 0x7FF;
        bool inside = x >= (int)(mx & 0x7FF) && x <= (int)((mx >> 16) & 0x7FF) &&
                      y >= (int)(my & 0x7FF) && y <= (int)((my >> 16) & 0x7FF);
        bool pass = inside == (((d->aux2 >> (4 + n)) & 1) != 0) && ((d->aux2 >> (8 + 4 * n + cid)) & 1);
        if (n == 0) {
            if (!pass) {
                return false;
            }
        } else {
            any = true;
            passed |= pass;
        }
    }
    return !any || passed;
}

/* A pixel's value at drawing coordinates (a copy's source, a host read):
 * the planes', the double buffer's nibble (DBLSRC: the high one)
 */
static uint8_t pixel_get(const lg1_t *g, const draw_t *d, int x, int y)
{
    int sx, sy;
    if (d->p <= 0 || !to_screen(d, x, y, &sx, &sy)) {
        return 0;
    }
    int i = sy * LG1_WIDTH + sx;
    if (d->p == PLANES_COLOUR) {
        return d->db ? (uint8_t)((g->vram[i] >> d->db_src) & 15) : g->vram[i];
    }
    return d->p == PLANES_PUP ? (g->aux[i] & 3) : (g->aux[i] >> 2) & 3;
}

/* The colour compare (COLORCOMP with AUX1's COLORCOMPLT, EQ, GT): whether
 * the source s may replace the pixel's d. REX3's specification has the same
 * compare, its conditions ORed, "for aiding in antialiased color index line
 * drawing" in colour index mode [REX3 3.3]; LG1's by sys/lg1hw.h's names
 * alone: LT where the source is less than what's there (ours, from REX3's
 * COMPARE(0) "src < dest"), on the colour planes' values (a buffer's nibble
 * with double buffers) before the logic op and the write mask (ours)
 */
static inline bool compare_pass(unsigned comp, uint8_t s, uint8_t d)
{
    return (comp & (s < d ? 1u : s == d ? 2u : 4u)) != 0;
}

/* A pixel at drawing coordinates: through XYWIN, the screen masks, the
 * colour compare, the logic op and the write mask. With double buffers the
 * value's low four bits go into the low nibble (DBLDST0), the high one
 * (DBLDST1) or both, each nibble under its four bits of the write mask
 * (ours: GL draws its back buffer so and the swap shows that nibble, see
 * did_mode()). The pop-up and clip ID planes take the low two bits
 */
static void pixel_put(lg1_t *g, draw_t *d, int x, int y, uint8_t s)
{
    int sx, sy;
    if (d->p <= 0 || !to_screen(d, x, y, &sx, &sy) || !masks_pass(g, d, sx, sy)) {
        return;
    }
    int i = sy * LG1_WIDTH + sx;
    uint8_t mask = d->wmask;
    if (d->p == PLANES_COLOUR) {
        uint8_t *q = &g->vram[i];
        if (d->db) {
            uint8_t v = *q;
            for (int k = 0; k < 2; k++) {
                int sh = 4 * k;
                uint8_t m = (uint8_t)((mask >> sh) & 15), dn = (uint8_t)((v >> sh) & 15);
                if ((d->db_dst & (1 << k)) && compare_pass(d->comp, s & 15, dn)) {
                    uint8_t r = (uint8_t)((dn & ~m) | (logic(d->op, s & 15, dn) & m));
                    v = (uint8_t)((v & ~(15 << sh)) | (r & 15) << sh);
                }
            }
            *q = v;
        } else if (compare_pass(d->comp, s, *q)) {
            *q = (uint8_t)((*q & ~mask) | (logic(d->op, s, *q) & mask));
        }
    } else {
        int sh = d->p == PLANES_PUP ? 0 : 2;
        uint8_t dv = (g->aux[i] >> sh) & 3, v = logic(d->op, s, dv) & mask & 3;
        g->aux[i] = (uint8_t)((g->aux[i] & ~((mask & 3) << sh)) | v << sh);
    }
    g->pixels++;
    if (sy != d->row) {
        if ((unsigned)d->row < LG1_HEIGHT) {
            g->line_ver[d->row]++;
            g->aux_ver[d->row] += d->p != PLANES_COLOUR;
        }
        d->row = sy;
    }
}

/* The drawing's last row's line key, at its end */
static void rows_done(lg1_t *g, draw_t *d)
{
    if ((unsigned)d->row < LG1_HEIGHT) {
        g->line_ver[d->row]++;
        g->aux_ver[d->row] += d->p != PLANES_COLOUR;
    }
    d->row = -1;
}

/* An ordered dither's threshold at a screen position, in sixteenths (ours:
 * where REX's dither puts its steps isn't known; a 4 x 4 Bayer matrix) */
static const uint8_t s_bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

/* A colour channel's top n bits: the integer part (0-255, 11 fraction
 * bits), dithered from the bits below (DITHER) */
static inline unsigned channel(int32_t v, int n, int dither)
{
    int i = v < 0 ? 0 : (v >> 11) > 255 ? 255 : (int)(v >> 11);
    int r = (i + ((dither << (8 - n)) >> 4)) >> (8 - n);
    return (unsigned)(r > (1 << n) - 1 ? (1 << n) - 1 : r);
}

/* The colour of the pixel at drawing coordinates (x, y): the colour index
 * (COLORREDI's integer; with DITHER its fraction dithered), or in RGB mode
 * an index made from the red, green and blue registers: 3-3-2 as bits 7:5
 * red, 4:3 blue, 2:0 green, with double buffers 1-2-1 as bit 3 red, 2:1
 * green, 0 blue (ours, from the colour maps IRIX loads for its RGB
 * visuals: palette segment 0's, segment 3's from 0x40). Then shading steps
 * the colours by their slopes
 */
static uint8_t colour_at(lg1_t *g, draw_t *d, int x, int y)
{
    int dith = (d->c & CMD_DITHER) ? s_bayer[(y + d->yoff) & 3][(x + d->xoff) & 3] : 0;
    uint8_t v;
    if (d->c & CMD_RGBMODE) {
        if (d->db) {
            v = (uint8_t)(channel(g->cur_color[0], 1, dith) << 3 | channel(g->cur_color[1], 2, dith) << 1 |
                          channel(g->cur_color[2], 1, dith));
        } else {
            v = (uint8_t)(channel(g->cur_color[0], 3, dith) << 5 | channel(g->cur_color[2], 2, dith) << 3 |
                          channel(g->cur_color[1], 3, dith));
        }
    } else {
        v = (uint8_t)((g->cur_color[0] + (dith << 7)) >> 11);
    }
    if (d->c & CMD_SHADE) {
        for (int k = 0; k < ((d->c & CMD_RGBMODE) ? 3 : 1); k++) {
            g->cur_color[k] += d->slope[k];
        }
    }
    return v;
}

/* The line stipple's bit now (LSPATTERN MSB first, LSMODE's bits 19:16 its
 * length less 17), then on: each bit for LSMODE's repeat count of pixels
 * (bits 7:0; GL writes its linestyle's repeat there and in bits 15:8, the
 * count a command starts with); 0 counts as 1 (ours)
 */
static bool ls_next(lg1_t *g)
{
    int len = (int)((g->lsmode >> 16) & 15) + 17;
    bool on = (g->lspattern >> (31 - (g->ls_bit % len))) & 1;
    if (--g->ls_cnt <= 0) {
        int rep = (int)(g->lsmode & 0xFF);
        g->ls_cnt = rep ? rep : 1;
        g->ls_bit = (g->ls_bit + 1) % len;
    }
    return on;
}

/* The source at a pattern-drawn pixel: the colour where both patterns'
 * bits are set, COLORBACK where ZPATTERN's is clear (ZOPAQUE) or the
 * stipple's (LSOPAQUE), else none (-1)
 */
static int patterned(lg1_t *g, draw_t *d, int x, int y)
{
    uint32_t c = d->c;
    bool zon = !(c & CMD_ENZPATTERN) || ((g->zpattern >> (31 - (g->z_bit++ & 31))) & 1);
    bool lon = !(c & CMD_ENLSPATTERN) || ls_next(g);
    if (zon && lon) {
        return colour_at(g, d, x, y);
    }
    if (c & CMD_SHADE) {
        colour_at(g, d, x, y);                         /* (the colours step on all the same: ours) */
    }
    if ((!zon && (c & CMD_ZOPAQUE)) || (zon && !lon && (c & CMD_LSOPAQUE))) {
        return d->db ? g->colorback & 15 : (int)(g->colorback & 0xFF);
    }
    return -1;
}

/* The drawing position (12.15 fixed point): where the last command left
 * it, or XSTART and YSTART as written (writing them sets it too). A command
 * with XYCONTINUE goes on from it; one without starts at XSAVE (the x a
 * block's rows start at, set with XSTART) and YSTART, so the position
 * written stays for the next: GL's wide lines draw their passes by GO
 * writes of XSTARTF alone, each from the same YSTART (ours, from that: IRIX's
 * context switch saves and restores REX's current and next registers both,
 * TOGGLECTXT between them; one set here, the drawing position apart)
 */
static inline int cur_x(const lg1_t *g) { return (int)((g->xcur >> 15) & 0xFFF); }
static inline int cur_y(const lg1_t *g) { return (int)((g->ycur >> 15) & 0xFFF); }
static inline void set_cur(lg1_t *g, int x, int y)
{
    g->xcur = ((uint32_t)x & 0xFFF) << 15;
    g->ycur = ((uint32_t)y & 0xFFF) << 15;
}

/* Which way a row goes: from XSAVE (its start) towards XEND when it stops
 * there (STOPONX, a block), so leftwards when XEND is left of it, else
 * rightwards. IRIX's X server copies to the right that way: its tile fills
 * double a 16 x 16 tile with copies such as XSTARTI 229 to XENDI 214 from
 * 16 to the left (rexTileRects()), the icon views' and labels' background.
 * As y goes from YSTART towards YEND; ours, from that (REX3's blocks run
 * the same way). GL's polygon spans (LRQPOLY) only run rightwards (ours:
 * GL sends them left edge first, and a span whose right edge is left of it
 * is empty)
 */
static inline int x_dir(const lg1_t *g, uint32_t c)
{
    return !(c & CMD_LRQPOLY) && (c & (CMD_STOPONX | CMD_BLOCK)) && (int)(g->xsave & 0xFFF) > xendi(g) ? -1 : 1;
}

static inline bool past_xend(const lg1_t *g, int x, int xdir)
{
    return xdir > 0 ? x > xendi(g) : x < xendi(g);
}

/* fast_span() for the pop-up or clip ID planes: each byte's two bits for
 * them (1:0, 3:2) under the write mask's low two, the rest kept, as
 * pixel_put() with SOURCE; the visible columns as for the colour planes
 * (x the drawing's, sy the screen row) */
static bool fast_aux_span(lg1_t *g, draw_t *d, uint32_t c, int x, int y, int sy, int count)
{
    unsigned en = d->aux2 & 15;
    uint8_t *row = (unsigned)sy < LG1_VRAM_ROWS ? &g->aux[sy * LG1_WIDTH] : NULL;
    int xlo = 0, xhi = LG1_WIDTH - 1;
    if (en && row) {
        uint32_t mx = g->smask[0], my = g->smask[1];
        int yy = sy & 0x7FF, l = (int)(mx & 0x7FF), r = (int)((mx >> 16) & 0x7FF);
        if (yy < (int)(my & 0x7FF) || yy > (int)((my >> 16) & 0x7FF)) {
            row = NULL;
        }
        xlo = l > xlo ? l : xlo;
        xhi = r < xhi ? r : xhi;
    }
    int sh = d->p == PLANES_PUP ? 0 : 2, ux = (x + d->xoff) & 0xFFF, written = 0;
    uint8_t m = (uint8_t)(d->wmask & 3), keep = (uint8_t)~(m << sh);
    uint8_t v[4];                                       /* (four colours at most without shading: the dither's) */
    if (!(c & CMD_SHADE)) {
        for (int k = 0; k < 4; k++) {
            v[k] = (uint8_t)((colour_at(g, d, x + k, y) & m) << sh);
        }
    }
    if (!(c & CMD_SHADE) && row && ux + count <= 4096) {     /* (no wrap of the 12-bit x inside it) */
        int sx0 = ux - 2048, i0 = sx0 < xlo ? xlo - sx0 : 0, i1 = count < xhi + 1 - sx0 ? count : xhi + 1 - sx0;
        uint8_t *q = row + sx0;
        int i = i0;
        for (; i < i1 && ((uintptr_t)(q + i) & 3); i++) {
            q[i] = (uint8_t)((q[i] & keep) | v[i & 3]);
        }
        if (i1 - i >= 4) {                              /* (the dither's four columns a word: little-endian) */
            uint32_t k4 = keep * 0x01010101u, v4 = (uint32_t)v[i & 3] | (uint32_t)v[(i + 1) & 3] << 8 |
                          (uint32_t)v[(i + 2) & 3] << 16 | (uint32_t)v[(i + 3) & 3] << 24;
            typedef uint32_t __attribute__((may_alias)) word_t;
            word_t *w = (word_t *)(void *)(q + i);
            for (; i + 4 <= i1; i += 4, w++) {
                *w = (*w & k4) | v4;
            }
        }
        for (; i < i1; i++) {
            q[i] = (uint8_t)((q[i] & keep) | v[i & 3]);
        }
        written = i1 > i0 ? i1 - i0 : 0;
    } else {
        for (int i = 0; i < count; i++) {
            uint8_t s = (c & CMD_SHADE) ? (uint8_t)((colour_at(g, d, x + i, y) & m) << sh) : v[i & 3];
            int sx = ((ux + i) & 0xFFF) - 2048;
            if (row && sx >= xlo && sx <= xhi) {
                row[sx] = (uint8_t)((row[sx] & keep) | s);
                written++;
            }
        }
    }
    if (written) {
        g->pixels += (uint32_t)written;
        if (sy != d->row) {
            if ((unsigned)d->row < LG1_HEIGHT) {
                g->line_ver[d->row]++;
                g->aux_ver[d->row]++;
            }
            d->row = sy;
        }
    }
    return true;
}

/* A pixel's byte as fast_span() writes it: the byte (dbm 0), or with double
 * buffers the low nibble (1), the high one (2), both (3), none (4: a
 * double-buffered write to neither buffer, counted all the same) */
static inline void fast_put(uint8_t *q, uint8_t v, unsigned dbm)
{
    switch (dbm) {
    case 0: *q = v; break;
    case 1: *q = (uint8_t)((*q & 0xF0) | (v & 15)); break;
    case 2: *q = (uint8_t)((*q & 0x0F) | (v & 15) << 4); break;
    case 3: *q = (uint8_t)((v & 15) * 0x11); break;
    default: break;
    }
}

/* A span the plain way (the colour planes (with double buffers: their
 * nibbles), no screen
 * masks but the first as a rectangle passing every clip ID (a GL window's),
 * no compare, the logic op SOURCE, every plane written, no patterns or host
 * data, rightwards: GL's and the X server's fills and clears) written
 * straight into its row: the same pixels and colours as pixel_put()'s way
 * (the colours step at hidden pixels too), without its per-pixel tests.
 * The pop-up and clip ID planes the same way under any write mask (their
 * two bits of each byte: the PROM clears both at power-on, 1.5 M pixels
 * that took the Tab5 ~1 s pixel by pixel while its chime began, 2026-12-08).
 * False if the span isn't such a one
 */
static bool fast_span(lg1_t *g, draw_t *d, uint32_t c, int x, int y, int count)
{
    unsigned en = d->aux2 & 15;
    bool aux = d->p == PLANES_PUP || d->p == PLANES_CID;
    if (g->slow_spans || !(d->p == PLANES_COLOUR || aux) || (!aux && (d->comp != 7 || d->wmask != 0xFF)) ||
        d->op != 3 || (c & (CMD_COLORAUX | CMD_ENZPATTERN | CMD_ENLSPATTERN | CMD_LOGICSRC)) || count <= 0 ||
        (en && (en != 1 || !(d->aux2 & 0x10) || ((d->aux2 >> 8) & 15) != 15))) {
        return false;
    }
    int sy = ((y + d->yoff) & 0xFFF) - 2048;
    if (aux) {
        return fast_aux_span(g, d, c, x, y, sy, count);
    }
    uint8_t *row = (unsigned)sy < LG1_VRAM_ROWS ? &g->vram[sy * LG1_WIDTH] : NULL;
    int xlo = 0, xhi = LG1_WIDTH - 1;                   /* the visible columns: the screen's, mask 1's */
    if (en && row) {
        uint32_t mx = g->smask[0], my = g->smask[1];
        int yy = sy & 0x7FF, l = (int)(mx & 0x7FF), r = (int)((mx >> 16) & 0x7FF);
        if (yy < (int)(my & 0x7FF) || yy > (int)((my >> 16) & 0x7FF)) {
            row = NULL;
        }
        xlo = l > xlo ? l : xlo;
        xhi = r < xhi ? r : xhi;
    }
    int ux = (x + d->xoff) & 0xFFF, written = 0;
    unsigned dbm = d->db ? (d->db_dst ? d->db_dst : 4u) : 0u;
    if (c & CMD_SHADE) {                                /* a colour a pixel */
        for (int i = 0; i < count; i++) {
            uint8_t v = colour_at(g, d, x + i, y);
            int sx = ((ux + i) & 0xFFF) - 2048;
            if (row && sx >= xlo && sx <= xhi) {
                fast_put(&row[sx], v, dbm);
                written++;
            }
        }
    } else if (row) {
        uint8_t v[4];                                   /* flat: four colours at most (the dither's columns) */
        for (int k = 0; k < 4; k++) {
            v[k] = colour_at(g, d, x + k, y);
        }
        if (ux + count <= 4096) {                       /* (no wrap of the 12-bit x inside it) */
            int sx0 = ux - 2048, i0 = sx0 < xlo ? xlo - sx0 : 0, i1 = count < xhi + 1 - sx0 ? count : xhi + 1 - sx0;
            if (i1 > i0) {
                uint8_t *q = row + sx0 + i0;
                if (!(c & CMD_DITHER) && (dbm == 0 || dbm == 3)) {
                    memset(q, dbm ? (v[0] & 15) * 0x11 : v[0], (size_t)(i1 - i0));
                } else {
                    for (int i = i0; i < i1; i++) {
                        fast_put(q++, v[i & 3], dbm);
                    }
                }
                written = i1 - i0;
            }
        } else {
            for (int i = 0; i < count; i++) {
                int sx = ((ux + i) & 0xFFF) - 2048;
                if (sx >= xlo && sx <= xhi) {
                    fast_put(&row[sx], v[i & 3], dbm);
                    written++;
                }
            }
        }
    }
    if (written) {
        g->pixels += (uint32_t)written;
        if (sy != d->row) {
            if ((unsigned)d->row < LG1_HEIGHT) {
                g->line_ver[d->row]++;
            }
            d->row = sy;
        }
    }
    return true;
}

/* One span at row y from x: to XEND (STOPONX, and in a block never past
 * it), or 32 pixels (LENGTH32), or the host's word (COLORAUX: RWAUX1's
 * four bytes, MSB first, with QUADMODE, its low byte without; with STOPONX
 * the word repeats to XEND: the X server's patterned fills), or one pixel
 * (a point: GL's, command 0x30000001), in the row's direction (x_dir()).
 * GL's polygons: a span a GO of XENDF (its right edge) from XSTARTI, the
 * colour from COLORREDF stepped by SLOPERED (SHADE), the polygon stipple
 * through ZPATTERN. Returns the x after it
 */
static int span(lg1_t *g, draw_t *d, int x, int y)
{
    uint32_t c = d->c;
    int xdir = x_dir(g, c);
    int dx = (int16_t)(g->xymove >> 16), dy = (int16_t)g->xymove;
    int limit = (c & CMD_LENGTH32) ? 32 : (c & CMD_STOPONX) ? 4096 : (c & CMD_COLORAUX) && (c & CMD_QUADMODE) ? 4 : 1;
    bool to_end = (c & CMD_STOPONX) || (c & CMD_BLOCK);
    uint8_t *src = g->row;
    int count = 0;                                      /* (to the limit, XEND, the 12-bit x's ends) */
    if (x >= 0 && x < 4096) {
        int room = xdir > 0 ? 4096 - x : x + 1;
        count = limit < room ? limit : room;
        if (to_end) {
            int left = xdir > 0 ? xendi(g) - x + 1 : x - xendi(g) + 1;
            count = left < 0 ? 0 : left < count ? left : count;
        }
    }
    if (d->p <= 0) {
        return x + xdir * count;
    }
    if (xdir > 0 && fast_span(g, d, c, x, y, count)) {
        return x + count;
    }
    if ((c & CMD_LOGICSRC) && count) {                  /* the source row read first: overlaps either way (ours) */
        for (int i = 0; i < count; i++) {
            src[i] = pixel_get(g, d, x + xdir * i + dx, y + dy);
        }
    }
    for (int i = 0; i < count; i++) {
        int xi = x + xdir * i, s;
        if (c & CMD_COLORAUX) {
            s = (c & CMD_QUADMODE) ? (uint8_t)(g->rwaux1 >> (24 - 8 * (i & 3))) : (uint8_t)g->rwaux1;
        } else if (c & (CMD_ENZPATTERN | CMD_ENLSPATTERN)) {
            s = patterned(g, d, xi, y);
        } else if (c & CMD_LOGICSRC) {
            s = src[i];
        } else {
            s = colour_at(g, d, xi, y);
        }
        if (s >= 0) {
            pixel_put(g, d, xi, y, (uint8_t)s);
        }
    }
    return x + xdir * count;
}

/* A line (XMAJOR with STOPONX: x steps by one towards XEND, y by
 * MINORSLOPE; STOPONY alone: y steps towards YEND, x by MINORSLOPE), from
 * (XSTART, YSTART) with their fractions, both ends drawn (ours), each
 * pixel at the coordinates' integer parts (GL's lines, __line() in its
 * libgl: dy / |dx| plus 256.0 as MINORSLOPE, the line started by MINORSLOPE's
 * GO write, its wide lines' passes by GO writes of YSTARTF or XSTARTF);
 * the stipple, shading and patterns as in spans. The drawing position is
 * left a step past the end
 */
static void line(lg1_t *g, draw_t *d)
{
    uint32_t c = d->c;
    bool xmajor = (c & CMD_XMAJOR) != 0;
    int32_t step = slope_of(g->minorslope);
    /* without XYCONTINUE from XSAVE (and XSTART's fraction: ours) and YSTART */
    int32_t xs = (c & CMD_XYCONTINUE) ? (int32_t)g->xcur : (int32_t)((g->xsave & 0xFFF) << 15 | (g->xstart & 0x7FFF));
    int32_t ys = (c & CMD_XYCONTINUE) ? (int32_t)g->ycur : (int32_t)g->ystart;
    if ((c & CMD_INITFRAC) && !(c & CMD_XYCONTINUE)) {
        /* INITFRAC: the start's fractions AUX1's FRACTION1:FRACTION0 as
           their top two bits, the rest 0. GL sets it in every command while
           subpixel() is off (its default; subpixel(TRUE) clears it:
           gl_clearcmdbit(), gl_setcmdbit() in its libgl) and keeps
           FRACTION 2 in AUX1 (0x2C2, 0x2E6): vertices at their pixels'
           centres, the line's steps as Bresenham's (ours, from the names
           and that use; gr_osview's lines) */
        int32_t f = (int32_t)(g->aux1 & AUX1_FRACTION) << 13;
        xs = (xs & ~0x7FFF) | f;
        ys = (ys & ~0x7FFF) | f;
    }
    int maj = (int)((xmajor ? xs : ys) >> 15), end = xmajor ? xendi(g) : yendi(g);
    int32_t minor = xmajor ? ys : xs;
    int dir = end >= maj ? 1 : -1;
    bool stops = (c & (xmajor ? CMD_STOPONX : CMD_STOPONY)) != 0;
    for (int n = 0; n < 4096; n++) {
        int x = xmajor ? maj : (int)(minor >> 15), y = xmajor ? (int)(minor >> 15) : maj;
        int s = (c & (CMD_ENZPATTERN | CMD_ENLSPATTERN)) ? patterned(g, d, x, y) : colour_at(g, d, x, y);
        if (s >= 0) {
            pixel_put(g, d, x, y, (uint8_t)s);
        }
        bool last = !stops || maj == end;
        maj += dir;
        minor += step;
        if (last) {
            break;
        }
    }
    int32_t mx = (int32_t)(((uint32_t)maj & 0xFFF) << 15);
    g->xcur = (uint32_t)(xmajor ? mx : minor) & 0x7FFFFFF;
    g->ycur = (uint32_t)(xmajor ? minor : mx) & 0x7FFFFFF;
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
 * each span takes the host's data (ZPATTERN, RWAUX1: a span a GO). Lines:
 * XMAJOR, or STOPONY without BLOCK. LSPATSAVE keeps the stipple where it
 * is for the commands after it without LSCONTINUE (GL's wide lines: each
 * pass from the same place). The antialiased opcodes draw as DRAW does
 * (ours: their weights not applied). Nothing in IRIX 5.3 was seen to
 * issue them: GL writes AWEIGHT once (gl_rex_init(): 0xDB987642, eight
 * 4-bit weights) and the kernel keeps it per context, but its smooth lines
 * and polygons and the X server draw with DRAW; REX3's specification
 * describes the scheme (its A_Edge_Top and _Bottom: one pixel a step
 * outside an edge, its coverage from the weights by the minor axis's
 * fraction) [REX3 3.6.2]
 */
static void rex_go(lg1_t *g)
{
    uint32_t c = g->command;
    int op = (int)(c & CMD_OPCODE);
    if (op == OP_LSPATSAVE) {
        g->ls_saved_bit = g->ls_bit;
        g->ls_saved_cnt = g->ls_cnt;
        return;
    }
    if (op != OP_DRAW && (op < OP_ANTITOP || op > OP_ANTIAUX)) {
        return;                                         /* (a NOP; LDPIXEL is a host read's: host_read()) */
    }
    if (op != OP_DRAW) {
        note(g, LOG_LINE, "LG1: REX's antialiased opcode %u drawn as DRAW (no weights)", (unsigned)op, 0);
    }
    log_command(g, c);
    g->draws++;
    draw_t d;
    setup(g, &d, c);
    c = d.c;
    if ((c & CMD_XMAJOR) || ((c & CMD_STOPONY) && !(c & CMD_BLOCK))) {
        line(g, &d);
        rows_done(g, &d);
        return;
    }
    int x = (c & CMD_XYCONTINUE) ? cur_x(g) : (int)(g->xsave & 0xFFF);
    int y = (c & CMD_XYCONTINUE) ? cur_y(g) : (int)((g->ystart >> 15) & 0xFFF);
    int ystep = yendi(g) >= y ? 1 : -1;
    if (!(c & CMD_ZCONTINUE)) {
        g->z_bit = 0;
    }
    for (int rows = 0; rows < 4096; rows++) {
        if (!(c & CMD_ZCONTINUE)) {
            g->z_bit = 0;                               /* (each span from the pattern's first bit: ours) */
        }
        x = span(g, &d, x, y);
        if (!(c & CMD_BLOCK) || !past_xend(g, x, x_dir(g, c))) {
            break;                                      /* a span, or a row the pattern or the host's word
                                                           didn't finish */
        }
        if (next_row(g, c, &x, &y, ystep) || !(c & CMD_STOPONY) ||
            (c & (CMD_COLORAUX | CMD_ENZPATTERN | CMD_ENLSPATTERN))) {
            break;                                      /* one row a GO (glyphs: a ZPATTERN each; the host's
                                                           pixels: a word each) */
        }
    }
    rows_done(g, &d);
    set_cur(g, x, y);
}

/* A GO read of RWAUX1 with LDPIXEL (opcode 3): the next four pixels for
 * the host. IRIX's lightInitInfo() reads twice and takes the second: a
 * read gives the word the read before it fetched (ours: a pipeline of one,
 * from that)
 */
static uint32_t host_read(lg1_t *g)
{
    uint32_t c = g->command, prev = g->readback, w = 0;
    draw_t d;
    setup(g, &d, c);
    int n = (c & CMD_QUADMODE) ? 4 : 1;
    int x = cur_x(g), y = cur_y(g);
    for (int i = 0; i < n; i++) {
        uint8_t v = pixel_get(g, &d, x + i, y);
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

/* A new stipple: the next command without LSCONTINUE starts at its first
 * bit, LSMODE's count (bits 15:8) its pixels on it (0 as 1: ours) */
static void ls_restart(lg1_t *g)
{
    int n = (int)((g->lsmode >> 8) & 0xFF);
    g->ls_saved_bit = 0;
    g->ls_saved_cnt = n ? n : 1;
}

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
    /* (XSTART and YSTART written set the drawing position too) */
    case 0x0C: g->xcur = g->xstart = (v & 0xFFF) << 15; g->xsave = v & 0xFFF; break;
    case 0x10: g->xcur = g->xstart = (v & 0x7FFFFF) << 4; g->xsave = (v >> 11) & 0xFFF; break;
    case 0x14: g->xcur = g->xstart = v & 0x7FFFFFF; g->xsave = (g->xstart >> 15) & 0xFFF; break;
    case 0x18: g->xend = (v & 0x7FFFFF) << 4; break;
    case 0x1C: g->ycur = g->ystart = (v & 0xFFF) << 15; break;
    case 0x20: g->ycur = g->ystart = (v & 0x7FFFFF) << 4; break;
    case 0x24: g->ycur = g->ystart = v & 0x7FFFFFF; break;
    case 0x28: g->yend = (v & 0x7FFFFF) << 4; break;
    case 0x2C: g->xsave = v & 0xFFF; break;
    case 0x30: g->minorslope = v; break;
    case 0x34: g->xymove = v; break;
    case 0x38: case 0x40: case 0x48: g->color[(reg - 0x38) >> 3] = (v & 0xFF) << 11; break;
    case 0x3C: case 0x44: case 0x4C: g->color[(reg - 0x3C) >> 3] = v & 0xFFFFF; break;
    case 0x50: case 0x54: case 0x58: g->slopecolor[(reg - 0x50) >> 2] = v; break;
    case 0x5C: g->colorback = v & 0xFF; break;
    case 0x60: g->zpattern = v; break;
    case 0x64: g->lspattern = v; ls_restart(g); break;
    case 0x68: g->lsmode = v & 0xFFFFF; ls_restart(g); break;
    case 0x6C: g->aweight = v; break;
    case 0x70: g->rwaux1 = v; break;
    case 0x74: g->rwaux2 = v; break;
    case 0x78: g->rwmask = v & 0xFFFF; break;
    case 0x7C: case 0x80: g->smask[(reg - 0x7C) >> 2] = v & 0x0FFF0FFF; break;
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
    /* (XSTART and YSTART read: the drawing position; IRIX's context switch
       saves it so) */
    case 0x0C: return g->xcur >> 15;
    case 0x10: return g->xcur >> 4;
    case 0x14: return g->xcur;
    case 0x18: return g->xend >> 4;
    case 0x1C: return g->ycur >> 15;
    case 0x20: return g->ycur >> 4;
    case 0x24: return g->ycur;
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
    case 0x47E8:                                        /* the DAC through the latch: a GO write's own byte
                                                           (IRIX's lightSetDisplayMode() writes the VC1 with
                                                           GO writes alone; the PROM writes the byte both
                                                           ways) */
        g->latch = (uint8_t)v;
        if (go) {
            dac_write(g, (int)(g->configsel & 7), g->latch);
        }
        return;
    case 0x47F0:                                        /* the VC1 through the latch */
        g->latch = (uint8_t)v;
        if (go) {
            vc1_write(g, (int)(g->configsel & 7), g->latch);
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
        *r &= 0x0FFF0FFF;                               /* (12 bits a half: the X server's carry its 2048) */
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
        if (go && reg == 0x70 && (g->command & CMD_OPCODE) == OP_LDPIXEL) {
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
    g->xcur = g->ycur = 0;
    g->readback = 0;
    memset(g->cur_color, 0, sizeof(g->cur_color));
    g->ls_bit = g->z_bit = 0;
    ls_restart(g);
    g->ls_cnt = g->ls_saved_cnt;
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

/* ---- What the presenter shows ----
 *
 * The presenter runs on another core (the Tab5) or thread (sdlsgi) beside
 * the emulation, a pass over the changed rows taking longer than a
 * retrace's worth of the emulated machine: read live, a GL program's
 * buffer swap (its retrace handler toggling the XMAP mode, then its next
 * frame drawn into the buffer just shown) falls inside a pass, and the
 * picture tears (buttonfly's flight on the Tab5: a doubled button, bands).
 * With lg1_frames() each retrace copies the picture as it stands (the rows
 * changed since that copy was last made, the display state) into the copy
 * the presenter isn't showing; lg1_signature() takes the latest for the
 * presenter's pass. Two copies: the presenter's and the other; while one
 * is being made, the latest is the presenter's (so it can't take one half
 * made). As the Archimedes and the Amiga in esp32arc and esp32ami.
 */
#define LATEST(st)      ((st) & 3u)
#define SHOWN(st)       (((st) >> 2) & 3u)

/* The picture's state, live or a copy's */
typedef struct {
    const uint8_t *vram, *aux, *vc1_ram, *vc1_reg, *xmap;
    const uint8_t *pup, *pup_any;       /* (a copy's: its pop-up planes packed; aux NULL) */
    const uint16_t *pal565;
    uint8_t dac_mask, sysctl;
} view_t;

static void live_view(const lg1_t *g, view_t *v)
{
    v->vram = g->vram;
    v->aux = g->aux;
    v->pup = v->pup_any = NULL;
    v->vc1_ram = g->vc1_ram;
    v->vc1_reg = g->vc1_reg;
    v->xmap = g->vc1_xmap;
    v->pal565 = g->pal565;
    v->dac_mask = g->dac_mask;
    v->sysctl = g->vc1_sysctl;
}

static void frame_view(const lg1_frame_t *f, view_t *v)
{
    v->vram = f->vram;
    v->aux = NULL;
    v->pup = f->pup;
    v->pup_any = f->pup_any;
    v->vc1_ram = f->vc1_ram;
    v->vc1_reg = f->vc1_reg;
    v->xmap = f->xmap;
    v->pal565 = f->pal565;
    v->dac_mask = f->dac_mask;
    v->sysctl = f->sysctl;
}

/* The picture's signature: what's drawn, the palette, system control and
 * the cursor (the runtimes redraw only when it changes: without the cursor
 * the pointer moved on the screen only when something else was drawn)
 */
static uint32_t live_signature(const lg1_t *g)
{
    return g->pixels * 2654435761u ^ g->pal_ver * 40503u ^ g->vc1_sysctl ^ g->cursor_ver * 0x9E3779B9u;
}

/* A row's pop-up planes (each aux byte's bits 1:0) packed for a copy
   (lg1_frame_t's pup); whether any pixel has one */
static bool pack_pup(uint8_t *dst, const uint8_t *aux)
{
    uint8_t any = 0;
    for (int i = 0; i < LG1_PUP_ROW; i++, aux += 4) {
        uint8_t b = (uint8_t)((aux[0] & 3) | (aux[1] & 3) << 2 | (aux[2] & 3) << 4 | (aux[3] & 3) << 6);
        dst[i] = b;
        any |= b;
    }
    return any != 0;
}

/* A copy of the picture (on the emulation's side, at a retrace) */
static void frame_copy(lg1_t *g)
{
    /* the latest the presenter's own while the other is made: it can take
       nothing half made, and its own copy is then the one it shows */
    uint32_t st = __atomic_load_n(&g->frame_state, __ATOMIC_ACQUIRE), want;
    do {
        want = (st & ~3u) | SHOWN(st);
    } while (!__atomic_compare_exchange_n(&g->frame_state, &st, want, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
    int c = (int)SHOWN(want) ^ 1;
    lg1_frame_t *f = &g->frame[c];
    for (int y = 0; y < LG1_HEIGHT; y++) {
        uint32_t lv = g->line_ver[y], av = g->aux_ver[y];
        if (f->row_ver[y] != lv) {                      /* (the planes that changed: a fill changes one) */
            if (lv - av != f->row_ver[y] - f->aux_ver[y]) {
                memcpy(f->vram + y * LG1_WIDTH, g->vram + y * LG1_WIDTH, LG1_WIDTH);
            }
            if (av != f->aux_ver[y]) {
                f->pup_any[y] = pack_pup(f->pup + y * LG1_PUP_ROW, g->aux + y * LG1_WIDTH);
            }
            f->row_ver[y] = lv;
            f->aux_ver[y] = av;
        }
    }
    if (f->vc1_ram_ver != g->vc1_ram_ver) {
        memcpy(f->vc1_ram, g->vc1_ram, LG1_VC1_RAM);
        f->vc1_ram_ver = g->vc1_ram_ver;
    }
    if (f->pal_ver != g->pal_ver) {
        memcpy(f->pal565, g->pal565, sizeof(f->pal565));
        memcpy(f->xmap, g->vc1_xmap, sizeof(f->xmap));
        f->pal_ver = g->pal_ver;
    }
    memcpy(f->vc1_reg, g->vc1_reg, sizeof(f->vc1_reg));
    f->dac_mask = g->dac_mask;
    f->sysctl = g->vc1_sysctl;
    f->signature = live_signature(g);
    st = __atomic_load_n(&g->frame_state, __ATOMIC_ACQUIRE);
    do {
        want = (st & ~3u) | (uint32_t)c;
    } while (!__atomic_compare_exchange_n(&g->frame_state, &st, want, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
}

void lg1_frames(lg1_t *g, uint8_t *mem)
{
    for (int i = 0; i < 2; i++) {
        lg1_frame_t *f = &g->frame[i];
        uint8_t *m = mem + (size_t)i * (LG1_FRAME_BYTES / 2);
        memset(m, 0, LG1_FRAME_BYTES / 2);
        f->vram = m;
        f->pup = m + LG1_WIDTH * LG1_HEIGHT;
        f->vc1_ram = f->pup + LG1_PUP_ROW * LG1_HEIGHT;
        memset(f->pup_any, 0, sizeof(f->pup_any));
        for (int y = 0; y < LG1_HEIGHT; y++) {          /* (every row's planes copied the first time) */
            f->aux_ver[y] = g->aux_ver[y] - 1;
            f->row_ver[y] = g->line_ver[y] - 2;
        }
        f->pal_ver = f->vc1_ram_ver = ~0u;
        f->signature = 0;
    }
    g->frame_state = 0;
    g->framed = true;
}

void lg1_vblank(lg1_t *g)
{
    g->frames++;
    if (g->framed) {
        frame_copy(g);
    }
}

/* The presenter's view: its copy, or the board as it is */
static void shown_view(const lg1_t *g, view_t *v)
{
    if (g->framed) {
        frame_view(&g->frame[SHOWN(__atomic_load_n(&g->frame_state, __ATOMIC_ACQUIRE))], v);
    } else {
        live_view(g, v);
    }
}

/* The display IDs along a row (the VC1, as IRIX's X server uses it; the
 * format VC2's [VC2 3.4.3] but byte-addressed and counted): a frame table
 * at the DID entry pointer (registers 0x40-0x41) of 16-bit pointers, one a
 * row; a row's table a 16-bit count, then that many (x << 5 | DID) records
 * in x's order, each DID from its x on. Returns the runs: their x starts
 * and their DIDs' modes (did_index()); without DIDs (system control bit 3
 * clear: ours) one run of mode 0
 */
static int did_runs(const view_t *v, int y, int *xs, uint8_t *modes, int max)
{
    xs[0] = 0;
    modes[0] = 0;
    if (!(v->sysctl & 0x08)) {
        return 1;
    }
    const uint8_t *r = v->vc1_ram;
    unsigned ep = (unsigned)(v->vc1_reg[0x40] << 8 | v->vc1_reg[0x41]);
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
        uint8_t mode = v->xmap[2 * did + 1];
        if (n && x <= xs[n - 1]) {
            modes[n - 1] = mode;                        /* (a record at the same x replaces the last) */
            continue;
        }
        xs[n] = x;
        modes[n++] = mode;
    }
    if (!n) {
        xs[0] = 0;
        modes[0] = 0;
        return 1;
    }
    xs[0] = 0;                                          /* ("the first X location must be 0") */
    return n;
}

/* A DID's XMAP mode (the low byte of its entry in the even bank, 0x00-0x3F:
 * the kernel's lightSetDisplayMode() and its buffer swaps write only those;
 * the X server's initial table puts the same in both): bits 3:2 the Bt479's
 * palette segment (OL3, OL2 in its normal mode: the X server loads its
 * default map into segment 1 and gives the screen DID 4, 0x0304; the PROM's
 * 0x0300 and segment 0); bit 0 a double-buffered window's 4-bit pixels, bit
 * 1 the buffer shown (its nibble: 0 the low one; the kernel's
 * lightRetraceHandler() swaps by toggling it), bits 7:4 the 16 colours' place
 * in the segment (buttonfly's DID 0x033F, its colour map at segment 3's
 * 0x30-0x3F; a 1-2-1 RGB map at 0x40 for 0x034D). The colour index a pixel
 * shows; ours, from those
 */
static inline uint8_t did_index(uint8_t mode, uint8_t pixel)
{
    return (mode & 1) ? (uint8_t)((mode & 0xF0) | ((pixel >> ((mode & 2) ? 4 : 0)) & 15)) : pixel;
}

void lg1_render_line(lg1_t *g, int y, uint16_t *dst)
{
    view_t v;
    shown_view(g, &v);
    if (y < 0 || y >= LG1_HEIGHT || !(v.sysctl & 0x04)) {
        memset(dst, 0, LG1_WIDTH * sizeof(uint16_t));
        return;
    }
    /* the colour planes through the display IDs' modes; the pop-up planes
       (p, nonzero) and the cursor (c) as palette segment 3's 0x10 | p and
       0x20 | c: where the X server keeps the pop-up menus' colours and the
       cursor's (red 0x21, white 0x22 for its arrow), never touching the
       Bt479's overlay colours (ours, from that) */
    const uint8_t *p = &v.vram[y * LG1_WIDTH];
    const uint8_t *o = v.aux ? &v.aux[y * LG1_WIDTH] : NULL;                     /* (live) */
    const uint8_t *q = v.pup && v.pup_any[y] ? &v.pup[y * LG1_PUP_ROW] : NULL;  /* (a copy's, packed) */
    const uint16_t *seg3 = &v.pal565[0x300];
    uint8_t m = v.dac_mask;
    int xs[32];
    uint8_t modes[32];
    int n = did_runs(&v, y, xs, modes, 32);
    for (int k = 0; k < n; k++) {
        int x0 = xs[k], x1 = k + 1 < n ? xs[k + 1] : LG1_WIDTH;
        x1 = x1 < LG1_WIDTH ? x1 : LG1_WIDTH;
        uint8_t mode = modes[k];
        const uint16_t *pal = &v.pal565[((mode >> 2) & 3) << 8];
        if (o) {
            for (int x = x0; x < x1; x++) {
                uint8_t pup = o[x] & 3;
                dst[x] = pup ? seg3[0x10 | pup] : pal[did_index(mode, p[x]) & m];
            }
        } else if (q) {
            for (int x = x0; x < x1; x++) {
                uint8_t pup = (q[x >> 2] >> (2 * (x & 3))) & 3;
                dst[x] = pup ? seg3[0x10 | pup] : pal[did_index(mode, p[x]) & m];
            }
        } else {
            for (int x = x0; x < x1; x++) {             /* (a copy's row without pop-up pixels: most) */
                dst[x] = pal[did_index(mode, p[x]) & m];
            }
        }
    }
    if (v.sysctl & 0x20) {                              /* (the cursor shown: cursor_on()) */
        int cy = y - ((v.vc1_reg[0x24] << 8 | v.vc1_reg[0x25]) - CURSOR_DY);
        int cx0 = (v.vc1_reg[0x22] << 8 | v.vc1_reg[0x23]) - CURSOR_DX;
        if (cy >= 0 && cy < 32) {
            unsigned ep = (unsigned)(v.vc1_reg[0x20] << 8 | v.vc1_reg[0x21]);
            const uint8_t *r = v.vc1_ram;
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

uint32_t lg1_signature(lg1_t *g)
{
    if (!g->framed) {
        return live_signature(g);
    }
    uint32_t st = __atomic_load_n(&g->frame_state, __ATOMIC_ACQUIRE), want;
    do {
        want = (st & ~(3u << 2)) | LATEST(st) << 2;
    } while (!__atomic_compare_exchange_n(&g->frame_state, &st, want, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
    return g->frame[LATEST(st)].signature;
}

uint32_t lg1_line_key(lg1_t *g, int y)
{
    if (g->framed) {
        const lg1_frame_t *f = &g->frame[SHOWN(__atomic_load_n(&g->frame_state, __ATOMIC_ACQUIRE))];
        return y >= 0 && y < LG1_HEIGHT ? f->row_ver[y] * 2654435761u ^ f->pal_ver : f->pal_ver;
    }
    return y >= 0 && y < LG1_HEIGHT ? g->line_ver[y] * 2654435761u ^ g->pal_ver : g->pal_ver;
}
