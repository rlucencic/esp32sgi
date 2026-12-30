#pragma once

/*
 * SGI Newport (NG1 / XL8 / XL24) graphics board for the Indy (IP24) and
 * Indigo2 (IP22), platform independent (no SDL, no host calls).
 *
 * Mapped at GIO64 slot 0 (0x1F0F0000..0x1F0F1FFF, 8 KB):
 *   - REX3 2D/3D rasterizer (0x0000..0x07FF set, 0x0800..0x0FFF set+go,
 *     0x1300..0x13FF global/config/status)
 *   - DCB (Display Control Bus) via DCBMODE / DCBDATA0 / DCBDATA1:
 *       addr 2: VC2 (Video Controller 2: timing, cursor position & 32x32 glyph)
 *       addr 4/5: CMAP0/CMAP1 (8192-entry 24-bit RGB palette)
 *       addr 6: XMAP9 (32 mode descriptors: 8-bit CI vs 24-bit RGB888)
 *       addr 1: BT445 / AB1 (revision probe)
 *
 * Framebuffer: 1280 x 1024 pixels, stored as 32-bit words (24-bit RGB888 or
 * 8-bit colour index in low byte, plus bit 31 = 1 when written in RGB mode so
 * mixed CI/RGB windows render accurately).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NEWPORT_WIDTH       1280
#define NEWPORT_HEIGHT      1024
#define NEWPORT_FB_BYTES    (NEWPORT_WIDTH * NEWPORT_HEIGHT * 4u)
#define NEWPORT_CMAP_SIZE   8192

typedef struct {
    uint32_t *fb;                   /* NEWPORT_WIDTH * NEWPORT_HEIGHT pixels (host-allocated) */
    uint32_t cmap[NEWPORT_CMAP_SIZE]; /* 0x00RRGGBB */
    uint32_t xmap_mode[32];         /* XMAP9 mode table */
    uint8_t xmap_cfg;
    uint8_t xmap_curs_cmap;
    uint8_t xmap_pup_cmap;
    uint8_t xmap_mode_idx;
    uint8_t xmap_mode_byte;

    /* VC2 (Video Controller 2) */
    uint16_t vc2_ram[32768];        /* 64 KB internal RAM (cursor glyph + DID + timing) */
    uint16_t vc2_reg[32];           /* VC2 IREGs: 0x00..0x1F */
    uint16_t vc2_ram_addr;
    uint8_t vc2_ireg_idx;

    /* CMAP address & staging */
    uint16_t cmap_addr;
    uint8_t cmap_byte;
    uint8_t cmap_rgb[3];

    /* BT445 RAMDAC */
    uint8_t bt445_addr;
    uint8_t bt445_reg[256];

    /* REX3 registers */
    uint32_t drawmode1;
    uint32_t drawmode0;
    uint32_t lsmode;
    uint32_t lspattern;
    uint32_t lspatsave;
    uint32_t zpattern;
    uint32_t colorback;
    uint32_t colorvram;
    uint32_t alpha;
    uint32_t xymove;
    uint32_t bres_d;
    uint32_t bres_s1;
    uint32_t bres_octinc1;
    uint32_t bres_rndinc2;
    uint32_t bres_e1;
    uint32_t bres_s2;
    uint32_t aweight0, aweight1;
    int32_t xstarti, xystarti, xyendi;
    uint32_t xstart, ystart, xend, yend;
    uint32_t xsave;
    uint32_t color_red, color_alpha, color_green, color_blue;
    uint32_t slope_red, slope_alpha, slope_green, slope_blue;
    uint32_t wrmask;
    uint32_t colori;
    uint32_t colorx;
    uint32_t host_rw0, host_rw1;
    uint32_t dcbmode;
    uint32_t dcbdata0, dcbdata1;
    uint32_t smask_x[5], smask_y[5];
    uint32_t topscan;
    uint32_t xywin;
    uint32_t clipmode;
    uint32_t config;

    /* PIO span/block cursor for HOST_RW0/HOST_RW1 transfers */
    int32_t pio_x, pio_y;
    bool pio_active;

    /* Vertical retrace state & render tracking */
    bool vblank;
    bool vblank_irq;
    uint32_t draws;
    uint64_t pixels;
    uint32_t gen;
    uint32_t row_gen[NEWPORT_HEIGHT];
    uint32_t cursor_key;
} newport_t;

void newport_init(newport_t *ng, uint32_t *fb);
void newport_reset(newport_t *ng);

uint32_t newport_read(newport_t *ng, uint32_t off, int size);
void newport_write(newport_t *ng, uint32_t off, int size, uint32_t val);

/* Call once per 60 Hz frame to advance vertical retrace */
void newport_vblank(newport_t *ng, bool in_vblank);

bool newport_video_on(const newport_t *ng);
uint32_t newport_signature(const newport_t *ng);
uint32_t newport_line_key(const newport_t *ng, int y);
void newport_render_line(const newport_t *ng, int y, uint16_t *dst_rgb565);
