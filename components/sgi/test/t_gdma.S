/*
 * The PIC's graphics DMA into LG1 and LG1's retrace latch (machine_test
 * gives this one an LG1 and checks its pixels):
 * - REX set up for the host's pixels (a block 8 x 2 from (100, 10), command
 *   0x302000A9: four a GO write of RWAUX1); one descriptor at 0x10000 as
 *   IRIX's Lg1PixelDma() builds them: two lines of 8 bytes from 0x20000,
 *   8 bytes skipped between them, the chain's last, to GO|RWAUX1. SYSID's
 *   done bit clear before, set after the start; the loaded registers;
 * - the retrace latch (local 1 bit 7) held clear while INT2's config bit 3
 *   is 0, set by the next retrace once it's 1, cleared by writing it 0 (as
 *   IRIX's lightRetrace() acknowledges it).
 */
#include "prom.h"
#define REX             0xBF3F0000
#define GDMA_DESC       0xBFAA0000
#define GDMA_CTL        0xBFAA0008
#define GDMA_NEXT       0xBFAA0014
#define GDMA_START      0xBFAA0100
#define INT2_CONFIG     0xBFB801DF
#define INT2_LOCAL1     0xBFB801CB
/* About 25 ms of the machine's time (the loop's fetches from the PROM) */
#define WAIT25MS        LI($t5, 200000); 1: addiu $t5, $t5, -1; bne $t5, $zero, 1b; nop
    .text
    VECTORS
    NO_IRQ
    START
    LI($t0, PIC_MEMCFG0)                    /* memory: bank 0 (8 MB) at 0, bank 1 at 8 MB */
    LI($t1, 0x01000102)
    sw $t1, 0($t0)
    /* the pixels: line 0 01..08, 8 bytes not drawn (0xEE), line 1 11..18 */
    LI($t0, 0xA0020000)
    LI($t1, 0x01020304)
    sw $t1, 0($t0)
    LI($t1, 0x05060708)
    sw $t1, 4($t0)
    LI($t1, 0xEEEEEEEE)
    sw $t1, 8($t0)
    sw $t1, 12($t0)
    LI($t1, 0x11121314)
    sw $t1, 16($t0)
    LI($t1, 0x15161718)
    sw $t1, 20($t0)
    /* the descriptor */
    LI($t0, 0xA0010000)
    LI($t1, 0x00020000)                     /* the buffer */
    sw $t1, 0($t0)
    LI($t1, 0x00008008)                     /* 8 bytes a line, the chain's last, to the device */
    sw $t1, 4($t0)
    LI($t1, 0x1F3F0870)                     /* REX's RWAUX1 with GO */
    sw $t1, 8($t0)
    LI($t1, 0x00080001)                     /* 8 bytes skipped, two lines */
    sw $t1, 12($t0)
    sw $zero, 16($t0)
    /* REX: the colour planes, all written, the source; the block */
    LI($t0, REX)
    LI($t1, 0x03FF0000)
    sw $t1, 0x08($t0)
    LI($t1, 0x20000000)
    sw $t1, 0x47A8($t0)
    ori $t1, $zero, 100
    sw $t1, 0x0C($t0)
    ori $t1, $zero, 10
    sw $t1, 0x1C($t0)
    ori $t1, $zero, 107
    sw $t1, 0x84($t0)
    ori $t1, $zero, 11
    sw $t1, 0x88($t0)
    LI($t1, 0x302000A9)
    sw $t1, 0x00($t0)
    /* the DMA */
    LI($t0, PIC_SYSID)
    lw $t1, 0($t0)
    nop
    andi $t1, $t1, 0x08
    CHECK($t1, 0, 1)                        /* not done before it starts */
    LI($t2, GDMA_DESC)
    LI($t1, 0x00010000)
    sw $t1, 0($t2)
    LI($t2, GDMA_START)
    sw $zero, 0($t2)
    WBFLUSH
    lw $t1, 0($t0)
    nop
    andi $t1, $t1, 0x08
    CHECK($t1, 0x08, 2)                     /* done */
    LI($t2, GDMA_CTL)
    lw $t1, 0($t2)
    nop
    CHECK($t1, 0x00008008, 3)               /* the descriptor's words loaded */
    LI($t2, GDMA_NEXT)
    lw $t1, 0($t2)
    nop
    CHECK($t1, 0, 4)
    /* the retrace latch */
    LI($t0, INT2_CONFIG)
    LI($t2, INT2_LOCAL1)
    ori $t1, $zero, 0x16                    /* bit 3 clear: held clear */
    sb $t1, 0($t0)
    WAIT25MS
    lbu $t1, 0($t2)
    nop
    andi $t1, $t1, 0x80
    CHECK($t1, 0, 5)
    ori $t1, $zero, 0x1E                    /* bit 3 set: the next retrace latches */
    sb $t1, 0($t0)
    WAIT25MS
    lbu $t1, 0($t2)
    nop
    andi $t1, $t1, 0x80
    CHECK($t1, 0x80, 6)
    ori $t1, $zero, 0x16                    /* cleared by writing bit 3 0 */
    sb $t1, 0($t0)
    lbu $t1, 0($t2)
    nop
    andi $t1, $t1, 0x80
    CHECK($t1, 0, 7)
    DONE
