/*
 * SGI Newport (NG1 / XL8 / XL24) graphics board emulation.
 *
 * Implements REX3 (raster engine), DCB (Display Control Bus), VC2 (cursor
 * and video timing), CMAP0/1 (8192-entry 24-bit LUT), and XMAP9 (mode
 * descriptors) sufficient for the Indy PROM graphics console, diagnostics,
 * IRIX textport, and 2D/RGB X11 rendering.
 */
#include <stdlib.h>
#include <string.h>
#include "newport.h"

/* REX3 register offsets (relative to 0x1F0F0000; +0x0800 triggers GO) */
enum {
    REX3_DRAWMODE1      = 0x0000,
    REX3_DRAWMODE0      = 0x0004,
    REX3_LSMODE         = 0x0008,
    REX3_LSPATTERN      = 0x000C,
    REX3_LSPATSAVE      = 0x0010,
    REX3_ZPATTERN       = 0x0014,
    REX3_COLORBACK      = 0x0018,
    REX3_COLORVRAM      = 0x001C,
    REX3_ALPHA          = 0x0020,
    REX3_SMASK0X        = 0x0028,
    REX3_SMASK0Y        = 0x002C,

    REX3_XSTART         = 0x0100,
    REX3_YSTART         = 0x0104,
    REX3_XEND           = 0x0108,
    REX3_YEND           = 0x010C,
    REX3_XSAVE          = 0x0110,
    REX3_XYMOVE         = 0x0114,
    REX3_BRES_D         = 0x0118,
    REX3_BRES_S1        = 0x011C,
    REX3_BRES_OCTINC1   = 0x0120,
    REX3_BRES_RNDINC2   = 0x0124,
    REX3_BRES_E1        = 0x0128,
    REX3_BRES_S2        = 0x012C,
    REX3_AWEIGHT0       = 0x0130,
    REX3_AWEIGHT1       = 0x0134,
    REX3_XSTARTF        = 0x0138,
    REX3_YSTARTF        = 0x013C,
    REX3_XENDF          = 0x0140,
    REX3_YENDF          = 0x0144,
    REX3_XSTARTI        = 0x0148,
    REX3_XENDF1         = 0x014C,
    REX3_XYSTARTI       = 0x0150,
    REX3_XYENDI         = 0x0154,
    REX3_XSTARTENDI     = 0x0158,

    REX3_COLOR_RED      = 0x0200,
    REX3_COLOR_ALPHA    = 0x0204,
    REX3_COLOR_GREEN    = 0x0208,
    REX3_COLOR_BLUE     = 0x020C,
    REX3_SLOPE_RED      = 0x0210,
    REX3_SLOPE_ALPHA    = 0x0214,
    REX3_SLOPE_GREEN    = 0x0218,
    REX3_SLOPE_BLUE     = 0x021C,
    REX3_WRMASK         = 0x0220,
    REX3_COLORI         = 0x0224,
    REX3_COLORX         = 0x0228,
    REX3_SLOPE_RED_I    = 0x022C,
    REX3_HOST_RW0       = 0x0230,
    REX3_HOST_RW1       = 0x0234,
    REX3_DCBMODE        = 0x0238,
    REX3_DCBDATA0       = 0x0240,
    REX3_DCBDATA1       = 0x0244,

    /* Global / CREG registers (0x1300..0x13FF) */
    REX3_SMASK1X        = 0x1300,
    REX3_SMASK1Y        = 0x1304,
    REX3_SMASK2X        = 0x1308,
    REX3_SMASK2Y        = 0x130C,
    REX3_SMASK3X        = 0x1310,
    REX3_SMASK3Y        = 0x1314,
    REX3_SMASK4X        = 0x1318,
    REX3_SMASK4Y        = 0x131C,
    REX3_TOPSCAN        = 0x1320,
    REX3_XYWIN          = 0x1324,
    REX3_CLIPMODE       = 0x1328,
    REX3_CONFIG         = 0x1330,
    REX3_STATUS         = 0x1338,
    REX3_STATUS_HOST    = 0x133C,
    REX3_DCB_RESET      = 0x1340,
};

/* DRAWMODE0 fields */
#define DM0_OPCODE_MASK     0x00000003u
#define DM0_NOP             0u
#define DM0_RD              1u
#define DM0_DRAW            2u
#define DM0_SCR2SCR         3u
#define DM0_ADRMODE_MASK    0x0000001Cu
#define DM0_ADRMODE_SHIFT   2
#define DM0_ADR_SPAN        0u
#define DM0_ADR_BLOCK       1u
#define DM0_ADR_ILINE       2u
#define DM0_ADR_FLINE       3u
#define DM0_ADR_ALINE       4u
#define DM0_ADR_TLINE       5u
#define DM0_ADR_BLINE       6u
#define DM0_DOSETUP         (1u << 5)
#define DM0_COLORHOST       (1u << 6)
#define DM0_ALPHAHOST       (1u << 7)
#define DM0_STOPONX         (1u << 8)
#define DM0_STOPONY         (1u << 9)
#define DM0_SKIPFIRST       (1u << 10)
#define DM0_SKIPLAST        (1u << 11)
#define DM0_ZPATTERN        (1u << 12)
#define DM0_LSENABLE        (1u << 13)
#define DM0_LSADVLAST       (1u << 14)
#define DM0_LENGTH32        (1u << 15)
#define DM0_ZOPAQUE         (1u << 16)
#define DM0_LSOPAQUE        (1u << 17)
#define DM0_SHADE           (1u << 18)
#define DM0_LRONLY          (1u << 19)
#define DM0_XYOFFSET        (1u << 20)

/* DRAWMODE1 fields */
#define DM1_PLANES_MASK     0x00000007u
#define DM1_YFLIP           (1u << 6)
#define DM1_RGBMODE         (1u << 15)
#define DM1_FASTCLEAR       (1u << 17)
#define DM1_LO_SHIFT        28

/* DCB device addresses (bits 10..7 of DCBMODE) */
#define DCB_VC2             0u
#define DCB_CMAP_ALL        1u
#define DCB_CMAP0           2u
#define DCB_CMAP1           3u
#define DCB_XMAP_ALL        4u
#define DCB_XMAP0           5u
#define DCB_XMAP1           6u
#define DCB_BT445           7u

/* VC2 IREG indices */
#define VC2_IREG_VIDEO_EP   0x00
#define VC2_IREG_CURS_EP    0x01
#define VC2_IREG_CURS_X     0x02
#define VC2_IREG_CURS_Y     0x03
#define VC2_IREG_SCAN_LEN   0x04
#define VC2_IREG_RAM_ADDR   0x05
#define VC2_IREG_VT_FRAME   0x06
#define VC2_IREG_VT_LINE    0x07
#define VC2_IREG_VT_FR_RUN  0x08
#define VC2_IREG_VT_LN_RUN  0x09
#define VC2_IREG_CONFIG     0x1F

/* Pixel bit 31 marks a 24-bit RGB888 pixel vs 8-bit CI pixel */
#define PIX_RGB_FLAG        0x80000000u

static inline uint16_t rgb888_to_565(uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

static inline void touch_row(newport_t *ng, int y)
{
    if ((unsigned)y < NEWPORT_HEIGHT) {
        ng->row_gen[y] = ++ng->gen;
    }
}

static inline uint32_t apply_rop(uint32_t src, uint32_t dst, unsigned lo)
{
    switch (lo & 0xF) {
    case 0:  return 0;
    case 1:  return src & dst;
    case 2:  return src & ~dst;
    case 3:  return src;
    case 4:  return ~src & dst;
    case 5:  return dst;
    case 6:  return src ^ dst;
    case 7:  return src | dst;
    case 8:  return ~(src | dst);
    case 9:  return ~(src ^ dst);
    case 10: return ~dst;
    case 11: return src | ~dst;
    case 12: return ~src;
    case 13: return ~src | dst;
    case 14: return ~(src & dst);
    default: return 0xFFFFFFFFu;
    }
}

static bool clip_ok(const newport_t *ng, int x, int y)
{
    if ((unsigned)x >= NEWPORT_WIDTH || (unsigned)y >= NEWPORT_HEIGHT) {
        return false;
    }
    uint32_t cm = ng->clipmode;
    for (int i = 0; i < 5; i++) {
        if (!(cm & (1u << i))) {
            continue;
        }
        int x0 = (int)((ng->smask_x[i] >> 16) & 0xFFFF);
        int x1 = (int)(ng->smask_x[i] & 0xFFFF);
        int y0 = (int)((ng->smask_y[i] >> 16) & 0xFFFF);
        int y1 = (int)(ng->smask_y[i] & 0xFFFF);
        if (x < x0 || x > x1 || y < y0 || y > y1) {
            return false;
        }
    }
    return true;
}

static void put_pixel(newport_t *ng, int x, int y, uint32_t color, bool rgb_mode)
{
    if (!ng->fb || !clip_ok(ng, x, y)) {
        return;
    }
    uint32_t *p = &ng->fb[(size_t)y * NEWPORT_WIDTH + (size_t)x];
    uint32_t dst = *p & 0x00FFFFFFu;
    uint32_t mask = ng->wrmask & 0x00FFFFFFu;
    if (!rgb_mode) {
        color &= 0xFFu;
        mask &= 0xFFu;
    } else {
        color &= 0x00FFFFFFu;
    }
    unsigned lo = (ng->drawmode1 >> DM1_LO_SHIFT) & 0xFu;
    uint32_t res = apply_rop(color, dst, lo);
    uint32_t out = (dst & ~mask) | (res & mask);
    *p = rgb_mode ? (out | PIX_RGB_FLAG) : (out & 0xFFu);
    ng->pixels++;
    touch_row(ng, y);
}

static uint32_t current_color(const newport_t *ng, bool *rgb_out)
{
    bool rgb = (ng->drawmode1 & DM1_RGBMODE) != 0;
    *rgb_out = rgb;
    if (ng->drawmode1 & DM1_FASTCLEAR) {
        return rgb ? (ng->colorvram & 0x00FFFFFFu) : (ng->colorvram & 0xFFu);
    }
    if (rgb) {
        uint32_t r = (ng->color_red >> 11) & 0xFFu;
        uint32_t g = (ng->color_green >> 11) & 0xFFu;
        uint32_t b = (ng->color_blue >> 11) & 0xFFu;
        return (r << 16) | (g << 8) | b;
    }
    return ng->colori & 0xFFu;
}

static void win_offset(const newport_t *ng, int *ox, int *oy)
{
    if (ng->drawmode0 & DM0_XYOFFSET) {
        *ox = (int16_t)(ng->xywin >> 16) - 4096;
        *oy = (int16_t)(ng->xywin & 0xFFFF) - 4096;
    } else {
        *ox = 0;
        *oy = 0;
    }
}

static void rex3_do_line(newport_t *ng, int x0, int y0, int x1, int y1)
{
    bool rgb;
    uint32_t col = current_color(ng, &rgb);
    int dx = abs(x1 - x0);
    int dy = -abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    bool skip_first = (ng->drawmode0 & DM0_SKIPFIRST) != 0;
    bool skip_last = (ng->drawmode0 & DM0_SKIPLAST) != 0;
    int step = 0;
    for (;;) {
        bool is_last = (x0 == x1 && y0 == y1);
        if (!(step == 0 && skip_first) && !(is_last && skip_last)) {
            put_pixel(ng, x0, y0, col, rgb);
        }
        if (is_last) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
        step++;
        if (step > 4096) {
            break;
        }
    }
}

static void rex3_do_block_or_span(newport_t *ng, bool is_block)
{
    int ox, oy;
    win_offset(ng, &ox, &oy);
    int x0 = (int)(int16_t)(ng->xstart >> 11);
    int y0 = (int)(int16_t)(ng->ystart >> 11);
    int x1 = (int)(int16_t)(ng->xend >> 11);
    int y1 = is_block ? (int)(int16_t)(ng->yend >> 11) : y0;

    if (ng->drawmode0 & DM0_COLORHOST) {
        /* Host will stream pixels via HOST_RW0 / HOST_RW1 */
        ng->pio_x = x0 + ox;
        ng->pio_y = y0 + oy;
        ng->pio_active = true;
        return;
    }

    bool rgb;
    uint32_t col = current_color(ng, &rgb);
    bool use_zpat = (ng->drawmode0 & DM0_ZPATTERN) != 0;
    bool zopaque = (ng->drawmode0 & DM0_ZOPAQUE) != 0;

    if (ng->drawmode0 & DM0_DOSETUP) {
        uint32_t oct = ng->bres_octinc1 & ~0x03000000u;
        if (x1 < x0) oct |= 0x02000000u; /* XDEC */
        if (is_block && y1 < y0) oct |= 0x01000000u; /* YDEC */
        ng->bres_octinc1 = oct;
    }

    if (ng->drawmode0 & DM0_LENGTH32) {
        /* 32-pixel pattern/span step (used for 1bpp glyphs & bitmaps) */
        int x = x0;
        int y = y0;
        int dx = (ng->bres_octinc1 & 0x02000000u) ? -1 : 1;
        int dy = (ng->bres_octinc1 & 0x01000000u) ? -1 : 1;
        bool stop_x = (ng->drawmode0 & DM0_STOPONX) != 0;
        for (int bit = 31; bit >= 0; bit--) {
            if (use_zpat) {
                bool set = (ng->zpattern & (1u << bit)) != 0;
                if (set) {
                    put_pixel(ng, x + ox, y + oy, col, rgb);
                } else if (zopaque) {
                    put_pixel(ng, x + ox, y + oy, ng->colorback, rgb);
                }
            } else {
                put_pixel(ng, x + ox, y + oy, col, rgb);
            }
            if (stop_x && x == x1) {
                x = (int)(int16_t)ng->xsave;
                y += dy;
                break;
            }
            x += dx;
        }
        ng->xstart = ((uint32_t)(uint16_t)x) << 11;
        ng->ystart = ((uint32_t)(uint16_t)y) << 11;
        return;
    }

    x0 += ox; x1 += ox;
    y0 += oy; y1 += oy;
    if (x0 > x1) {
        int t = x0; x0 = x1; x1 = t;
    }
    if (y0 > y1) {
        int t = y0; y0 = y1; y1 = t;
    }
    for (int y = y0; y <= y1; y++) {
        int bit = 31;
        for (int x = x0; x <= x1; x++) {
            if (use_zpat) {
                bool set = (ng->zpattern & (1u << bit)) != 0;
                if (set) {
                    put_pixel(ng, x, y, col, rgb);
                } else if (zopaque) {
                    put_pixel(ng, x, y, ng->colorback, rgb);
                }
                bit = (bit - 1) & 31;
            } else {
                put_pixel(ng, x, y, col, rgb);
            }
        }
    }
}

static void rex3_do_scr2scr(newport_t *ng)
{
    if (!ng->fb) {
        return;
    }
    int ox, oy;
    win_offset(ng, &ox, &oy);
    int x0 = (int)(int16_t)(ng->xstart >> 11) + ox;
    int y0 = (int)(int16_t)(ng->ystart >> 11) + oy;
    int x1 = (int)(int16_t)(ng->xend >> 11) + ox;
    int y1 = (int)(int16_t)(ng->yend >> 11) + oy;
    int dx = (int16_t)(ng->xymove >> 16);
    int dy = (int16_t)(ng->xymove & 0xFFFF);

    int sx = (x0 <= x1) ? 1 : -1;
    int sy = (y0 <= y1) ? 1 : -1;
    /* Copy in reverse if destination overlaps source in copy direction */
    if (dx > 0 && sx > 0) { int t = x0; x0 = x1; x1 = t; sx = -1; }
    if (dy > 0 && sy > 0) { int t = y0; y0 = y1; y1 = t; sy = -1; }

    for (int y = y0; ; y += sy) {
        int dst_y = y + dy;
        for (int x = x0; ; x += sx) {
            int dst_x = x + dx;
            if ((unsigned)x < NEWPORT_WIDTH && (unsigned)y < NEWPORT_HEIGHT &&
                clip_ok(ng, dst_x, dst_y)) {
                uint32_t p = ng->fb[(size_t)y * NEWPORT_WIDTH + (size_t)x];
                put_pixel(ng, dst_x, dst_y, p & 0x00FFFFFFu, (p & PIX_RGB_FLAG) != 0);
            }
            if (x == x1) {
                break;
            }
        }
        if (y == y1) {
            break;
        }
    }
}

static void rex3_go(newport_t *ng)
{
    ng->draws++;
    ng->pio_active = false;
    uint32_t op = ng->drawmode0 & DM0_OPCODE_MASK;
    uint32_t adr = (ng->drawmode0 & DM0_ADRMODE_MASK) >> DM0_ADRMODE_SHIFT;
    if (op == DM0_DRAW) {
        if (adr == DM0_ADR_SPAN) {
            rex3_do_block_or_span(ng, false);
        } else if (adr == DM0_ADR_BLOCK) {
            rex3_do_block_or_span(ng, true);
        } else {
            int ox, oy;
            win_offset(ng, &ox, &oy);
            int x0 = (int)(int16_t)(ng->xstart >> 11) + ox;
            int y0 = (int)(int16_t)(ng->ystart >> 11) + oy;
            int x1 = (int)(int16_t)(ng->xend >> 11) + ox;
            int y1 = (int)(int16_t)(ng->yend >> 11) + oy;
            rex3_do_line(ng, x0, y0, x1, y1);
        }
    } else if (op == DM0_RD) {
        int ox, oy;
        win_offset(ng, &ox, &oy);
        ng->pio_x = (int)(int16_t)(ng->xstart >> 11) + ox;
        ng->pio_y = (int)(int16_t)(ng->ystart >> 11) + oy;
        ng->pio_active = true;
    } else if (op == DM0_SCR2SCR) {
        rex3_do_scr2scr(ng);
    }
}

static uint32_t rex3_host_read(newport_t *ng)
{
    if (!ng->fb) return 0;
    int ox, oy;
    win_offset(ng, &ox, &oy);
    int x0 = (int)(int16_t)(ng->xstart >> 11) + ox;
    int x1 = (int)(int16_t)(ng->xend >> 11) + ox;
    int y1 = (int)(int16_t)(ng->yend >> 11) + oy;
    uint32_t v = 0;
    if ((unsigned)ng->pio_x < NEWPORT_WIDTH && (unsigned)ng->pio_y < NEWPORT_HEIGHT) {
        v = ng->fb[(size_t)ng->pio_y * NEWPORT_WIDTH + (size_t)ng->pio_x] & 0x00FFFFFFu;
    }
    ng->pio_x++;
    if (ng->pio_x > x1) {
        ng->pio_x = x0;
        ng->pio_y++;
        if (ng->pio_y > y1) {
            ng->pio_active = false;
        }
    }
    return v;
}

static void rex3_host_rw(newport_t *ng, uint32_t val)
{
    if (!ng->pio_active) {
        return;
    }
    int ox, oy;
    win_offset(ng, &ox, &oy);
    int x0 = (int)(int16_t)(ng->xstart >> 11) + ox;
    int x1 = (int)(int16_t)(ng->xend >> 11) + ox;
    int y1 = (int)(int16_t)(ng->yend >> 11) + oy;
    bool rgb = (ng->drawmode1 & DM1_RGBMODE) != 0;

    if (ng->drawmode0 & DM0_ZPATTERN) {
        /* 32-bit monochrome bitmap pattern (MSB first) */
        for (int bit = 31; bit >= 0; bit--) {
            bool set = (val & (1u << bit)) != 0;
            if (set) {
                bool c_rgb;
                uint32_t col = current_color(ng, &c_rgb);
                put_pixel(ng, ng->pio_x, ng->pio_y, col, c_rgb);
            } else if (ng->drawmode0 & DM0_ZOPAQUE) {
                put_pixel(ng, ng->pio_x, ng->pio_y, ng->colorback, rgb);
            }
            ng->pio_x++;
            if (ng->pio_x > x1) {
                ng->pio_x = x0;
                ng->pio_y++;
                if (ng->pio_y > y1) {
                    ng->pio_active = false;
                }
                break;
            }
        }
        return;
    }

    if (rgb) {
        put_pixel(ng, ng->pio_x, ng->pio_y, val & 0x00FFFFFFu, true);
        ng->pio_x++;
        if (ng->pio_x > x1) {
            ng->pio_x = x0;
            ng->pio_y++;
        }
    } else {
        /* Packed 8-bit pixels (4 per 32-bit word, big-endian) */
        for (int s = 24; s >= 0; s -= 8) {
            put_pixel(ng, ng->pio_x, ng->pio_y, (val >> s) & 0xFFu, false);
            ng->pio_x++;
            if (ng->pio_x > x1) {
                ng->pio_x = x0;
                ng->pio_y++;
                break;
            }
        }
    }
    if (ng->pio_y > y1) {
        ng->pio_active = false;
    }
}

/* ---- DCB (Display Control Bus): VC2, CMAP0/1, XMAP9, BT445 ---- */

static uint32_t dcb_read(newport_t *ng)
{
    unsigned addr = (ng->dcbmode >> 7) & 0xFu;
    unsigned reg = (ng->dcbmode >> 4) & 0x7u;
    switch (addr) {
    case DCB_BT445:
        if (reg == 0) return (uint32_t)ng->bt445_addr * 0x01010101u;
        return (uint32_t)ng->bt445_reg[ng->bt445_addr] * 0x01010101u;
    case DCB_VC2:
        if (reg == 1) {
            /* VC2 IREG read (16-bit in upper or lower half) */
            uint16_t v = ng->vc2_reg[ng->vc2_ireg_idx & 0x1F];
            return ((uint32_t)v << 16) | v;
        }
        if (reg == 3) {
            /* VC2 RAM read */
            uint16_t v = ng->vc2_ram[ng->vc2_ram_addr & 0x7FFF];
            ng->vc2_ram_addr = (uint16_t)((ng->vc2_ram_addr + 1) & 0x7FFF);
            return ((uint32_t)v << 16) | v;
        }
        return 0;
    case DCB_CMAP_ALL:
    case DCB_CMAP0:
    case DCB_CMAP1:
        if (reg == 0 || reg == 4) {
            /* Status: FIFO empty (bit 3 = 1) */
            return 0x08080808u;
        }
        if (reg == 1 || reg == 6) {
            /* Revision ID (rev 5) */
            return 0x05050505u;
        }
        return ng->cmap[ng->cmap_addr & (NEWPORT_CMAP_SIZE - 1)] << 8;
    case DCB_XMAP_ALL:
    case DCB_XMAP0:
    case DCB_XMAP1:
        if (reg == 0) {
            return (uint32_t)ng->xmap_cfg * 0x01010101u;
        }
        if (reg == 1) {
            /* XMAP9 revision 1 (24-bit XL24) */
            return 0x01010101u;
        }
        if (reg == 2) {
            /* XMAP9 FIFO status: empty/ready (bits 1..0 = 0x02) */
            return 0x02020202u;
        }
        if (reg == 3) {
            return (uint32_t)ng->xmap_curs_cmap * 0x01010101u;
        }
        if (reg == 4) {
            return (uint32_t)ng->xmap_pup_cmap * 0x01010101u;
        }
        if (reg == 5) {
            /* XM9_CRS_MODE_REG_DATA (byte or word read) */
            uint32_t m = ng->xmap_mode[ng->xmap_mode_idx & 31];
            unsigned width = ng->dcbmode & 3u;
            if (width == 1) {
                uint8_t bv = (uint8_t)(m >> ((3u - (ng->xmap_mode_byte & 3u)) * 8u));
                ng->xmap_mode_byte = (uint8_t)((ng->xmap_mode_byte + 1u) & 3u);
                return (uint32_t)bv * 0x01010101u;
            }
            return m;
        }
        if (reg == 7) {
            return (uint32_t)((ng->xmap_mode_idx << 2) | (ng->xmap_mode_byte & 3u)) * 0x01010101u;
        }
        return 0;
    default:
        return 0;
    }
}

static void dcb_write(newport_t *ng, int size, uint32_t val)
{
    unsigned addr = (ng->dcbmode >> 7) & 0xFu;
    unsigned reg = (ng->dcbmode >> 4) & 0x7u;
    unsigned width = (ng->dcbmode & 0x3u); /* 0=4B, 1=1B, 2=2B, 3=3B */
    uint8_t b = (size == 1) ? (uint8_t)val : (uint8_t)(val >> 24);
    uint16_t h = (size == 2) ? (uint16_t)val : (uint16_t)(val >> 16);

    switch (addr) {
    case DCB_BT445:
        if (reg == 0) ng->bt445_addr = b;
        else ng->bt445_reg[ng->bt445_addr] = b;
        break;

    case DCB_VC2:
        if (reg == 0) {
            /* VC2_REGADDR_INDEX: index (1 byte) or index+data (3 bytes) */
            if (width == 1 || size == 1) {
                ng->vc2_ireg_idx = b;
            } else {
                ng->vc2_ireg_idx = (uint8_t)(val >> 24);
                uint16_t d = (uint16_t)((val >> 8) & 0xFFFFu);
                ng->vc2_reg[ng->vc2_ireg_idx & 0x1F] = d;
                if (ng->vc2_ireg_idx == 7) { /* VC2_IREG_RADDR */
                    ng->vc2_ram_addr = d & 0x7FFF;
                } else if (ng->vc2_ireg_idx == VC2_IREG_CURS_X ||
                           ng->vc2_ireg_idx == VC2_IREG_CURS_Y ||
                           ng->vc2_ireg_idx == 0x10 || ng->vc2_ireg_idx == VC2_IREG_CONFIG) {
                    ng->cursor_key = ++ng->gen;
                }
            }
        } else if (reg == 1) {
            /* VC2_REGADDR_IREG: 16-bit data write to selected IREG */
            ng->vc2_reg[ng->vc2_ireg_idx & 0x1F] = h;
            if (ng->vc2_ireg_idx == 7) {
                ng->vc2_ram_addr = h & 0x7FFF;
            }
            ng->cursor_key = ++ng->gen;
        } else if (reg == 3) {
            /* VC2_REGADDR_RAM: 16-bit RAM write */
            ng->vc2_ram[ng->vc2_ram_addr & 0x7FFF] = h;
            ng->vc2_ram_addr = (uint16_t)((ng->vc2_ram_addr + 1) & 0x7FFF);
            ng->cursor_key = ++ng->gen;
        }
        break;

    case DCB_CMAP_ALL:
    case DCB_CMAP0:
    case DCB_CMAP1:
        if (reg == 0) {
            /* Palette address low/high (2 bytes) */
            ng->cmap_addr = (uint16_t)(h & (NEWPORT_CMAP_SIZE - 1));
            ng->cmap_byte = 0;
        } else if (reg == 2) {
            /* RGB palette data (3 bytes in top 24 bits, or low 24 bits) */
            uint32_t rgb = (size == 4) ? ((val >> 8) & 0x00FFFFFFu) : (val & 0x00FFFFFFu);
            ng->cmap[ng->cmap_addr & (NEWPORT_CMAP_SIZE - 1)] = rgb;
            ng->cmap_addr = (uint16_t)((ng->cmap_addr + 1) & (NEWPORT_CMAP_SIZE - 1));
            ng->gen++;
            for (int y = 0; y < NEWPORT_HEIGHT; y++) {
                ng->row_gen[y] = ng->gen;
            }
        }
        break;

    case DCB_XMAP_ALL:
    case DCB_XMAP0:
    case DCB_XMAP1:
        if (reg == 0) {
            ng->xmap_cfg = b;
        } else if (reg == 3) {
            ng->xmap_curs_cmap = b;
        } else if (reg == 4) {
            ng->xmap_pup_cmap = b;
        } else if (reg == 5) {
            /* XM9_CRS_MODE_REG_DATA */
            if (width == 1 || size == 1) {
                unsigned shift = (3u - (ng->xmap_mode_byte & 3u)) * 8u;
                ng->xmap_mode[ng->xmap_mode_idx & 31] =
                    (ng->xmap_mode[ng->xmap_mode_idx & 31] & ~(0xFFu << shift)) | ((uint32_t)b << shift);
                ng->xmap_mode_byte = (uint8_t)((ng->xmap_mode_byte + 1u) & 3u);
            } else {
                ng->xmap_mode[ng->xmap_mode_idx & 31] = val;
            }
        } else if (reg == 7) {
            /* XM9_CRS_MODE_REG_INDEX: bits 6..2 = mode (0..31), bits 1..0 = byte (0..3) */
            ng->xmap_mode_idx = (uint8_t)((b >> 2) & 31);
            ng->xmap_mode_byte = (uint8_t)(b & 3);
        }
        break;

    default:
        break;
    }
}

void newport_init(newport_t *ng, uint32_t *fb)
{
    memset(ng, 0, sizeof(*ng));
    ng->fb = fb;
    newport_reset(ng);
}

void newport_reset(newport_t *ng)
{
    uint32_t *fb = ng->fb;
    memset(ng, 0, sizeof(*ng));
    ng->fb = fb;
    if (fb) {
        memset(fb, 0, NEWPORT_FB_BYTES);
    }
    ng->wrmask = 0x00FFFFFFu;
    ng->config = 0x00000000u; /* 24-bit XL24 present */
    ng->vc2_reg[VC2_IREG_CONFIG] = 0x0001u; /* video enabled */
    /* Sensible default ANSI/greyscale palette for early console output */
    for (int i = 0; i < 256; i++) {
        uint32_t g = (uint32_t)i;
        ng->cmap[i] = (g << 16) | (g << 8) | g;
    }
    ng->cmap[0] = 0x000000u;
    ng->cmap[1] = 0xFFFFFFu;
    ng->gen = 1;
    for (int y = 0; y < NEWPORT_HEIGHT; y++) {
        ng->row_gen[y] = 1;
    }
}

uint32_t newport_read(newport_t *ng, uint32_t off, int size)
{
    (void)size;
    off &= 0x1FFCu;
    uint32_t r = off;
    if (r >= 0x0800 && r < 0x1000) {
        r -= 0x0800;
    }
    switch (r) {
    case REX3_DRAWMODE1:    return ng->drawmode1;
    case REX3_DRAWMODE0:    return ng->drawmode0;
    case REX3_LSMODE:       return ng->lsmode;
    case REX3_LSPATTERN:    return ng->lspattern;
    case REX3_LSPATSAVE:    return ng->lspatsave;
    case REX3_ZPATTERN:     return ng->zpattern;
    case REX3_COLORBACK:    return ng->colorback;
    case REX3_COLORVRAM:    return ng->colorvram;
    case REX3_ALPHA:        return ng->alpha;
    case REX3_SMASK0X:      return ng->smask_x[0];
    case REX3_SMASK0Y:      return ng->smask_y[0];
    case REX3_XSTARTI:      return (uint32_t)ng->xstarti;
    case REX3_XYSTARTI:     return (uint32_t)ng->xystarti;
    case REX3_XYENDI:       return (uint32_t)ng->xyendi;
    case REX3_XSTART:       return ng->xstart;
    case REX3_YSTART:       return ng->ystart;
    case REX3_XEND:         return ng->xend;
    case REX3_YEND:         return ng->yend;
    case REX3_XSAVE:        return ng->xsave;
    case REX3_XYMOVE:       return ng->xymove;
    case REX3_BRES_D:       return ng->bres_d;
    case REX3_BRES_S1:      return ng->bres_s1;
    case REX3_BRES_OCTINC1: return ng->bres_octinc1;
    case REX3_BRES_RNDINC2: return ng->bres_rndinc2;
    case REX3_BRES_E1:      return ng->bres_e1;
    case REX3_BRES_S2:      return ng->bres_s2;
    case REX3_AWEIGHT0:     return ng->aweight0;
    case REX3_AWEIGHT1:     return ng->aweight1;
    case REX3_COLOR_RED:    return ng->color_red;
    case REX3_COLOR_ALPHA:  return ng->color_alpha;
    case REX3_COLOR_GREEN:  return ng->color_green;
    case REX3_COLOR_BLUE:   return ng->color_blue;
    case REX3_SLOPE_RED:    return ng->slope_red;
    case REX3_SLOPE_ALPHA:  return ng->slope_alpha;
    case REX3_SLOPE_GREEN:  return ng->slope_green;
    case REX3_SLOPE_BLUE:   return ng->slope_blue;
    case REX3_WRMASK:       return ng->wrmask;
    case REX3_COLORI:       return ng->colori;
    case REX3_COLORX:       return ng->colorx;
    case REX3_HOST_RW0:     return ng->pio_active ? rex3_host_read(ng) : ng->host_rw0;
    case REX3_HOST_RW1:     return ng->pio_active ? rex3_host_read(ng) : ng->host_rw1;
    case REX3_DCBMODE:      return ng->dcbmode;
    case REX3_DCBDATA0:     return dcb_read(ng);
    case REX3_DCBDATA1:     return ng->dcbdata1;
    case REX3_SMASK1X:      return ng->smask_x[1];
    case REX3_SMASK1Y:      return ng->smask_y[1];
    case REX3_SMASK2X:      return ng->smask_x[2];
    case REX3_SMASK2Y:      return ng->smask_y[2];
    case REX3_SMASK3X:      return ng->smask_x[3];
    case REX3_SMASK3Y:      return ng->smask_y[3];
    case REX3_SMASK4X:      return ng->smask_x[4];
    case REX3_SMASK4Y:      return ng->smask_y[4];
    case REX3_TOPSCAN:      return ng->topscan;
    case REX3_XYWIN:        return ng->xywin;
    case REX3_CLIPMODE:     return ng->clipmode;
    case REX3_CONFIG:       return ng->config;
    case REX3_STATUS:
    case REX3_STATUS_HOST: {
        /* Bit 7: vblank, bits 2..0: REX3 revision (2), GFX/BB idle (0) */
        uint32_t st = 0x00000002u | (ng->vblank ? 0x00000080u : 0u);
        return st;
    }
    default:
        return 0;
    }
}

void newport_write(newport_t *ng, uint32_t off, int size, uint32_t val)
{
    (void)size;
    off &= 0x1FFCu;
    bool go = (off >= 0x0800 && off < 0x1000);
    uint32_t r = go ? (off - 0x0800) : off;

    switch (r) {
    case REX3_DRAWMODE1:    ng->drawmode1 = val; break;
    case REX3_DRAWMODE0:    ng->drawmode0 = val; break;
    case REX3_LSMODE:       ng->lsmode = val & 0x0FFFFFFFu; break;
    case REX3_LSPATTERN:    ng->lspattern = val; break;
    case REX3_LSPATSAVE:    ng->lspatsave = val; break;
    case REX3_ZPATTERN:     ng->zpattern = val; break;
    case REX3_COLORBACK:    ng->colorback = val; break;
    case REX3_COLORVRAM:    ng->colorvram = val; break;
    case REX3_ALPHA:        ng->alpha = val & 0x000000FFu; break;
    case REX3_SMASK0X:      ng->smask_x[0] = val; break;
    case REX3_SMASK0Y:      ng->smask_y[0] = val; break;
    case REX3_XYMOVE:       ng->xymove = val; break;
    case REX3_BRES_D:       ng->bres_d = val & 0x07FFFFFFu; break;
    case REX3_BRES_S1:      ng->bres_s1 = val & 0x0001FFFFu; break;
    case REX3_BRES_OCTINC1: ng->bres_octinc1 = val & 0x070FFFFFu; break;
    case REX3_BRES_RNDINC2: ng->bres_rndinc2 = val & 0xFF1FFFFFu; break;
    case REX3_BRES_E1:      ng->bres_e1 = val & 0x0000FFFFu; break;
    case REX3_BRES_S2:      ng->bres_s2 = val & 0x03FFFFFFu; break;
    case REX3_AWEIGHT0:     ng->aweight0 = val; break;
    case REX3_AWEIGHT1:     ng->aweight1 = val; break;
    case REX3_XSTARTF:      ng->xstart = val & 0x07FFFF80u; ng->xsave = (val >> 11) & 0xFFFFu; break;
    case REX3_YSTARTF:      ng->ystart = val & 0x07FFFF80u; break;
    case REX3_XENDF:
    case REX3_XENDF1:       ng->xend = val & 0x07FFFF80u; break;
    case REX3_YENDF:        ng->yend = val & 0x07FFFF80u; break;
    case REX3_XSTARTI:
        ng->xstarti = (int32_t)val;
        ng->xstart = (val & 0xFFFFu) << 11;
        ng->xsave = val & 0xFFFFu;
        break;
    case REX3_XYSTARTI:
        ng->xystarti = (int32_t)val;
        ng->xstart = ((val >> 16) & 0xFFFFu) << 11;
        ng->ystart = (val & 0xFFFFu) << 11;
        ng->xsave = (val >> 16) & 0xFFFFu;
        break;
    case REX3_XYENDI:
        ng->xyendi = (int32_t)val;
        ng->xend = ((val >> 16) & 0xFFFFu) << 11;
        ng->yend = (val & 0xFFFFu) << 11;
        break;
    case REX3_XSTARTENDI:
        ng->xstart = ((val >> 16) & 0xFFFFu) << 11;
        ng->xend = (val & 0xFFFFu) << 11;
        ng->xsave = (val >> 16) & 0xFFFFu;
        break;
    case REX3_XSTART:       ng->xstart = val & 0x07FFFF80u; ng->xsave = (val >> 11) & 0xFFFFu; break;
    case REX3_YSTART:       ng->ystart = val & 0x07FFFF80u; break;
    case REX3_XEND:         ng->xend = val & 0x07FFFF80u; break;
    case REX3_YEND:         ng->yend = val & 0x07FFFF80u; break;
    case REX3_XSAVE:        ng->xsave = val & 0x0000FFFFu; break;
    case REX3_COLOR_RED:    ng->color_red = val & 0x00FFFFFFu; break;
    case REX3_COLOR_ALPHA:  ng->color_alpha = val & 0x000FFFFFu; break;
    case REX3_COLOR_GREEN:  ng->color_green = val & 0x000FFFFFu; break;
    case REX3_COLOR_BLUE:   ng->color_blue = val & 0x000FFFFFu; break;
    case REX3_SLOPE_RED:    ng->slope_red = (val & 0x80000000u) ? (((0u - val) & 0x007FFFFFu) | 0x00800000u) : (val & 0x007FFFFFu); break;
    case REX3_SLOPE_ALPHA:  ng->slope_alpha = (val & 0x80000000u) ? (((0u - val) & 0x0007FFFFu) | 0x00080000u) : (val & 0x0007FFFFu); break;
    case REX3_SLOPE_GREEN:  ng->slope_green = (val & 0x80000000u) ? (((0u - val) & 0x0007FFFFu) | 0x00080000u) : (val & 0x0007FFFFu); break;
    case REX3_SLOPE_BLUE:   ng->slope_blue = (val & 0x80000000u) ? (((0u - val) & 0x0007FFFFu) | 0x00080000u) : (val & 0x0007FFFFu); break;
    case REX3_WRMASK:       ng->wrmask = val & 0x00FFFFFFu; break;
    case REX3_COLORI:       ng->colori = val; break;
    case REX3_COLORX:       ng->colorx = val; break;
    case REX3_HOST_RW0:
        ng->host_rw0 = val;
        rex3_host_rw(ng, val);
        return;
    case REX3_HOST_RW1:
        ng->host_rw1 = val;
        rex3_host_rw(ng, val);
        return;
    case REX3_DCBMODE:      ng->dcbmode = val; break;
    case REX3_DCBDATA0:     ng->dcbdata0 = val; dcb_write(ng, size, val); break;
    case REX3_DCBDATA1:     ng->dcbdata1 = val; break;
    case REX3_SMASK1X:      ng->smask_x[1] = val; break;
    case REX3_SMASK1Y:      ng->smask_y[1] = val; break;
    case REX3_SMASK2X:      ng->smask_x[2] = val; break;
    case REX3_SMASK2Y:      ng->smask_y[2] = val; break;
    case REX3_SMASK3X:      ng->smask_x[3] = val; break;
    case REX3_SMASK3Y:      ng->smask_y[3] = val; break;
    case REX3_SMASK4X:      ng->smask_x[4] = val; break;
    case REX3_SMASK4Y:      ng->smask_y[4] = val; break;
    case REX3_TOPSCAN:      ng->topscan = val & 0x000003FFu; break;
    case REX3_XYWIN:        ng->xywin = val; break;
    case REX3_CLIPMODE:     ng->clipmode = val & 0x00001FFFu; break;
    case REX3_CONFIG:       ng->config = val; break;
    case REX3_DCB_RESET:    break;
    default:                break;
    }

    if (go) {
        rex3_go(ng);
    }
}

void newport_vblank(newport_t *ng, bool in_vblank)
{
    if (in_vblank && !ng->vblank) {
        ng->vblank_irq = true;
    }
    ng->vblank = in_vblank;
}

bool newport_video_on(const newport_t *ng)
{
    return (ng->vc2_reg[VC2_IREG_CONFIG] & 0x0001u) != 0;
}

uint32_t newport_signature(const newport_t *ng)
{
    return ng->gen ^ (ng->cursor_key * 2654435761u);
}

uint32_t newport_line_key(const newport_t *ng, int y)
{
    if ((unsigned)y >= NEWPORT_HEIGHT) {
        return 0;
    }
    return ng->row_gen[y] ^ (ng->cursor_key * 2654435761u);
}

void newport_render_line(const newport_t *ng, int y, uint16_t *dst)
{
    if ((unsigned)y >= NEWPORT_HEIGHT || !ng->fb) {
        memset(dst, 0, NEWPORT_WIDTH * sizeof(uint16_t));
        return;
    }
    const uint32_t *row = ng->fb + (size_t)y * NEWPORT_WIDTH;
    for (int x = 0; x < NEWPORT_WIDTH; x++) {
        uint32_t p = row[x];
        uint32_t rgb = (p & PIX_RGB_FLAG) ? (p & 0x00FFFFFFu) : ng->cmap[p & 0x1FFFu];
        dst[x] = rgb888_to_565(rgb);
    }

    /* Hardware 32x32 2bpp cursor from VC2 */
    if (ng->vc2_reg[VC2_IREG_CONFIG] & 0x0002u) {
        int cy = (int)(int16_t)ng->vc2_reg[VC2_IREG_CURS_Y] - 31;
        int cx = (int)(int16_t)ng->vc2_reg[VC2_IREG_CURS_X] - 31;
        int dy = y - cy;
        if (dy >= 0 && dy < 32) {
            uint16_t base = ng->vc2_reg[VC2_IREG_CURS_EP] & 0x7FFF;
            /* Two 32x32 bitplanes (each row = 2 x 16-bit words) */
            uint32_t p0 = ((uint32_t)ng->vc2_ram[(base + dy * 2) & 0x7FFF] << 16) |
                          ng->vc2_ram[(base + dy * 2 + 1) & 0x7FFF];
            uint32_t p1 = ((uint32_t)ng->vc2_ram[(base + 64 + dy * 2) & 0x7FFF] << 16) |
                          ng->vc2_ram[(base + 64 + dy * 2 + 1) & 0x7FFF];
            for (int dx = 0; dx < 32; dx++) {
                int x = cx + dx;
                if ((unsigned)x >= NEWPORT_WIDTH) {
                    continue;
                }
                unsigned shift = 31u - (unsigned)dx;
                unsigned c = (((p1 >> shift) & 1u) << 1) | ((p0 >> shift) & 1u);
                if (c == 1) {
                    dst[x] = 0xF800u; /* SGI red cursor */
                } else if (c == 2) {
                    dst[x] = 0xFFFFu; /* white outline */
                } else if (c == 3) {
                    dst[x] = 0x0000u; /* black */
                }
            }
        }
    }
}
