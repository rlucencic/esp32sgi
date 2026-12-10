#pragma once

/*
 * The IRIS Indigo's Entry graphics board, LG1 ("Light"): 1024 x 768, 8
 * bits a pixel, 60 Hz; the REX drawing chip (no SGI document is public:
 * its registers and commands from NetBSD's sgimips gio/light.c and
 * lightreg.h, the facts MAME's light.cpp has found compared, and what the
 * IP12 PROM and IRIX send, traced on the emulator: docs/hardware.md), the
 * VC1 video controller (timing, the cursor, its 32 KB of static RAM), the
 * Bt479 RAMDAC (Brooktree's 1991 data book: 1024 x 24 palette RAM, 15
 * overlay colours, a read mask, windows), 1 MB of video RAM: 1024 x 1024
 * pixels, the top 768 rows shown. No machine here.
 *
 * The board answers at 0x1F3F0000 (head 0): REX's drawing registers at
 * 0x000-0x08C, its configuration registers at 0x4790-0x47FC; offset bit 11
 * (0x800) on any of them is GO: a write stores the value and starts the
 * command, a read of the command register starts it too. The DAC and the
 * VC1 sit behind an 8-bit latch: a plain write fills it, a GO write moves
 * it to the device the configuration select register addresses; a GO read
 * fills it from the device, a plain read returns it.
 *
 * The drawing engine (lg1.c says what each command bit does here and how
 * sure that is; the bits' names are IRIX's sys/lg1hw.h): spans and blocks
 * from (XSTART, YSTART) to (XEND, YEND) in the colour index COLORREDI, or
 * ZPATTERN's 32 bits (MSB first) with COLORBACK where they're clear
 * (ZOPAQUE), or copied from XYMOVE's offset (LOGICSRC), or the host's pixels
 * four a word through RWAUX1 (written, or read back); lines stepping in x
 * or y by MINORSLOPE, the line stipple (LSPATTERN, LSMODE); shading (the
 * colours stepped by their slopes), RGB mode's dithered colours; a logic op
 * (bits 31:28, OpenGL's order: 3 is the source), the write mask (XSTATE's
 * or RWMASK's); at the coordinates plus XYWIN less 2048 (GL's windows),
 * through the screen masks and the clip ID planes (AUX2's low bits: GL's
 * clipping); into the planes AUX2's top three bits choose (IRIX's
 * lightSetDestinationPlanes(): 1 the eight colour planes, 2 the pop-up
 * planes, 3 the clip ID planes), the colour planes as two 4-bit buffers
 * with AUX1's DOUBLEBUF (GL's double buffering; the display ID's mode
 * shows one). Unknown commands and registers are logged once.
 *
 * Everything here may live in PSRAM on the Tab5 (lg1_t and its memory):
 * the CPU reaches it only through the bus's slow path.
 */
#include <stdbool.h>
#include <stdint.h>

#define LG1_WIDTH       1024
#define LG1_HEIGHT      768
#define LG1_VRAM_ROWS   1024
#define LG1_VC1_RAM     32768
/* The memory the board needs from its host: the video RAM's colour planes,
 * its pop-up and clip ID planes (a byte a pixel here: bits 1:0, 3:2), the
 * VC1's RAM
 */
#define LG1_MEM_BYTES   (2 * LG1_WIDTH * LG1_VRAM_ROWS + LG1_VC1_RAM)
/* The memory lg1_frames() takes: two copies of the shown picture (its rows'
 * colour planes, their pop-up planes at 2 bits a pixel, the VC1's RAM; the
 * clip ID planes aren't shown: 1.9 MB instead of 3.1 since 2026-12-10, the
 * room the Tab5's translator needed) */
#define LG1_PUP_ROW     (LG1_WIDTH / 4)
#define LG1_FRAME_BYTES (2 * (LG1_WIDTH * LG1_HEIGHT + LG1_PUP_ROW * LG1_HEIGHT + LG1_VC1_RAM))

/* A copy of the shown picture as a retrace left it (lg1_frames()) */
typedef struct {
    uint8_t *vram, *pup, *vc1_ram;  /* the shown rows (in lg1_frames()' memory): their colour planes,
                                       their pop-up planes (pixel x in bits 2(x & 3) + 1:2(x & 3) of
                                       byte x / 4 of a row's LG1_PUP_ROW), and the VC1's RAM */
    uint8_t pup_any[LG1_HEIGHT];    /* a row has pop-up pixels (most have none) */
    uint8_t vc1_reg[128], xmap[128];
    uint16_t pal565[1024 + 16];
    uint8_t dac_mask, sysctl;
    uint32_t row_ver[LG1_HEIGHT];   /* each row's line_ver when copied */
    uint32_t aux_ver[LG1_HEIGHT];   /* ... and its aux_ver */
    uint32_t pal_ver, vc1_ram_ver, signature;
} lg1_frame_t;

typedef struct {
    uint8_t *vram;                  /* 1024 x 1024 pixels, row by row: the colour planes */
    uint8_t *aux;                   /* the same pixels' pop-up (bits 1:0) and clip ID planes (3:2) */
    uint8_t *vc1_ram;               /* the VC1's 32 KB */
    void (*log)(void *ctx, const char *text);
    void *ctx;

    /* REX: the drawing registers as kept (the fixed-point ones with 15
       fraction bits: XSTARTI's integer << 15) */
    uint32_t command, aux1, xstate, xstart, ystart, xend, yend, xsave, minorslope, xymove;
    uint32_t color[3], slopecolor[3], colorback, zpattern, lspattern, lsmode, aweight;
    uint32_t rwaux1, rwaux2, rwmask, smask[8], aux2, diagvram, diagcid, wclock, configsel, togglectxt;
    uint32_t xywin;
    uint32_t xcur, ycur;            /* the drawing position (12.15) as the last command left it; XSTART and
                                       YSTART above hold what was written */
    uint32_t readback;              /* a host read's next word (its pipeline) */
    uint8_t latch;                  /* the 8-bit latch to the DAC and the VC1 */
    int32_t cur_color[3];           /* the colours as shading leaves them (SHADECONTINUE goes on from them) */
    int ls_bit, ls_cnt;             /* the line stipple: its bit, the pixels left on it (LSCONTINUE) */
    int ls_saved_bit, ls_saved_cnt; /* where a command without LSCONTINUE starts it (LSPATSAVE) */
    int z_bit;                      /* ZPATTERN's next bit (ZCONTINUE) */

    /* VC1 */
    uint16_t vc1_addr;
    uint8_t vc1_reg[128];
    uint8_t vc1_xmap[128];
    uint8_t vc1_sysctl;
    uint8_t vc1_pending;            /* the last byte through the mode table or the RAM (read at 0x80) */
    int cursor_shown_y;            /* the cursor's top row as last shown (its rows redrawn when it moves) */
    uint32_t cursor_ver;            /* the cursor's moves and pattern changes (in the picture's signature) */

    /* Bt479 */
    uint8_t dac_addr, dac_step;     /* ADDR0-7, ADDRa,b (R, G, B) */
    bool dac_overlay;               /* the address was set in overlay mode */
    uint8_t dac_rgb[3];             /* the colour being written or read */
    uint8_t dac_mask, dac_cr0, dac_cr1, dac_flood[2];
    uint8_t dac_window[128];
    uint8_t palette[1024][3];
    uint8_t overlay[16][3];
    uint16_t pal565[1024 + 16];     /* the palette and overlays as RGB565 */

    /* video */
    uint32_t frames;                /* vertical retraces so far */
    uint32_t line_ver[LG1_HEIGHT];  /* each shown row's changes (the presenter's line keys) */
    uint32_t aux_ver[LG1_HEIGHT];   /* ... of them its pop-up and clip ID planes' (the copies take the
                                       planes that changed) */
    uint32_t vc1_ram_ver;           /* the VC1's RAM's writes */
    bool framed;                    /* the presenter shows copies (lg1_frames()) */
    lg1_frame_t frame[2];
    uint32_t frame_state;           /* bits 1:0 the latest copy, 3:2 the presenter's (atomic) */
    uint32_t pal_ver;               /* palette changes */
    uint32_t draws, pixels;         /* commands done, pixels written */
    bool slow_spans;                /* (tests: every span pixel by pixel, as fast_span()'s reference) */
    uint32_t logged_regs;           /* unknown registers' first accesses logged (by bit) */
    uint32_t seen_cmd[64];          /* command words logged once */
    int seen_n;
    uint8_t row[4096];              /* a copy's source row */
} lg1_t;

void lg1_init(lg1_t *g, uint8_t *mem, void (*log)(void *ctx, const char *text), void *ctx);
void lg1_reset(lg1_t *g);
/* A bus access at offset (0x0000-0x7FFF in head 0's space): 32-bit
 * registers; narrower accesses take their lanes (big-endian)
 */
uint32_t lg1_read(lg1_t *g, uint32_t off, int size);
void lg1_write(lg1_t *g, uint32_t off, int size, uint32_t v);
/* A vertical retrace (the machine's 60 Hz) */
void lg1_vblank(lg1_t *g);
/* The presenter (on another core or thread) shows copies of the picture,
 * each taken at a retrace, LG1_FRAME_BYTES of mem for them; after
 * lg1_init(). Without, it reads the board as it is (and tears when a
 * program changes the picture meanwhile: a GL program's buffer swap)
 */
void lg1_frames(lg1_t *g, uint8_t *mem);
/* The video is on (the VC1's system control) */
static inline bool lg1_video_on(const lg1_t *g)
{
    return (g->vc1_sysctl & 0x04) != 0;
}
/* The presenter's side. A value that changes whenever the picture does;
 * with lg1_frames() it also takes the latest copy for the presenter's
 * pass: what lg1_render_line() and lg1_line_key() then describe (so call
 * it first, as the runtimes' presenters do)
 */
uint32_t lg1_signature(lg1_t *g);
/* A shown row as RGB565 (1024 pixels): the video RAM through the read mask
 * and the palette (black with the video off)
 */
void lg1_render_line(lg1_t *g, int y, uint16_t *dst);
/* A value that changes whenever the row's picture does */
uint32_t lg1_line_key(lg1_t *g, int y);
