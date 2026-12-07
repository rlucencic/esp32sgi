/* The DSP56001 behind HPC1.5's DSP interface (ip12.c, "The DSP56001"):
 * the CPU puts a DSP program into the SRAM (P:$E000 = SRAM word $2000)
 * and data (Y:$8020-$8023 = words $20-$23), starts the DSP (MISCSR 8)
 * and watches it: HANDTX to the CPU's interrupt (CINTSTAT bit 1, INT2
 * local 1 bit 4 through CINTMASK), the CPU's HANDTX read to the DSP's
 * INTSTAT bit 5, the audio chip's register 5 through port B (the revision,
 * 10), its register 10 (the rate: machine_test.c looks), a DMA of four
 * words to memory sign-extended (MISCSR bit 6), COUNTER counting, INTPOL
 * bit 7 rising to INTSTAT bit 7.
 *
 * The DSP program (a56, Quinn Jensen's assembler):
 *    org p:$e000
 *    movep #$abcd,y:$ffe6
 *    movep #0,x:$ffe0
 *    movep #$7f00,x:$ffe2
 *    movep #$4500,x:$ffe4
 *    nop
 *    movep x:$ffe4,a1
 *    move a1,y:$8010
 *    movep #$6500,x:$ffe4
 *    movep #$7fff,x:$ffe2
 *    movep #$6a04,x:$ffe4
 *    movep #$2a04,x:$ffe4
 *    movep #$6a04,x:$ffe4
 *    movep #$48,y:$ffec
 *    movep #$ff,y:$ffe9
 *    movep #4,y:$ffe0
 *    movep #0,y:$ffe1
 *    movep #$10,y:$ffe2
 *    movep #$8020,y:$ffe3
 *    movep #3,y:$ffe4
 *   dmaw
 *    jclr #0,y:$ffe8,dmaw
 *    movep #$fffffe,y:$ffe8
 *   w5
 *    jclr #5,y:$ffe8,w5
 *    move #$55,a1
 *    move a1,y:$8011
 *    movep y:$ffe5,a1
 *    move a1,y:$8013
 *    rep #$400
 *    nop
 *    movep y:$ffe5,a1
 *    move a1,y:$8014
 *    movep #0,y:$ffeb
 *    movep #$80,y:$ffeb
 *    movep y:$ffe8,a1
 *    move a1,y:$8012
 *    movep #$f00d,y:$ffe6
 *   fin
 *    jmp fin
 */
#include "prom.h"
#define DSPIF       0xBFB80180      /* + 0x14 COUNTER, 0x18 HANDTX, 0x20 CINTSTAT, 0x24 CINTMASK, 0x30 MISCSR */
#define SRAM        0xBFBE0000      /* word w at + 4w: Y:$8000 + w, P:$E000 at word $2000 */
#define WAIT_TX(n)  LI($t5, 400000); 81: lw $t1, 0x20($t0); nop; andi $t1, $t1, 2; bne $t1, $zero, 82f; nop; \
                    addiu $t5, $t5, -1; bne $t5, $zero, 81b; nop; 82: CHECK($t1, 2, n)
    .text
    VECTORS
    NO_IRQ
    START
    LI($t0, PIC_MEMCFG0)                    /* memory: bank 0 (8 MB) at 0, bank 1 at 8 MB (t_scsi.S) */
    LI($t1, 0x01000102)
    sw $t1, 0($t0)
    LI($t0, 0xBFC01000)                     /* the DSP program into P:$E000 */
    LI($t1, SRAM + 0x8000)
    ori $t2, $zero, 64
1:  lw $t3, 0($t0)
    addiu $t0, $t0, 4
    sw $t3, 0($t1)
    addiu $t2, $t2, -1
    bne $t2, $zero, 1b
    addiu $t1, $t1, 4
    LI($t1, SRAM + 0x80)                    /* Y:$8020-$8023: the DMA's words */
    LI($t3, 0x800001)
    sw $t3, 0($t1)
    LI($t3, 0x7FFFFF)
    sw $t3, 4($t1)
    sw $zero, 8($t1)
    LI($t3, 0x123456)
    sw $t3, 12($t1)
    LI($t4, 0xA0100000)                     /* where they go: 0x00100000 */
    LI($t3, 0x55555555)
    sw $t3, 0($t4)
    sw $t3, 4($t4)
    sw $t3, 8($t4)
    sw $t3, 12($t4)
    sw $t3, 16($t4)
    LI($t0, DSPIF)
    lw $t1, 0x30($t0)                       /* MISCSR: the DSP held since the reset */
    nop
    CHECK($t1, 1, 1)
    ori $t1, $zero, 2
    sw $t1, 0x24($t0)                       /* CINTMASK: the DSP's HANDTX */
    sw $zero, 0x20($t0)
    ori $t1, $zero, 8
    sw $t1, 0x30($t0)                       /* MISCSR 8: it runs from P:$E000 */
    WAIT_TX(2)
    LI($t2, INT2)
    lbu $t3, 0xB($t2)                       /* local 1 status bit 4 */
    nop
    andi $t3, $t3, 0x10
    CHECK($t3, 0x10, 3)
    lw $t1, 0x18($t0)                       /* HANDTX (the read: the DSP's INTSTAT bit 5) */
    nop
    CHECK($t1, 0xABCD, 4)
    LI($t1, 0xFFFFFFFD)
    sw $t1, 0x20($t0)                       /* CINTSTAT bit 1 cleared by writing 0 to it */
    lw $t1, 0x20($t0)
    nop
    andi $t1, $t1, 0xFE                     /* (bit 0: the DMA may have ended by now) */
    CHECK($t1, 0, 5)                        /* the other 1s written left nothing set */
    lbu $t3, 0xB($t2)
    nop
    andi $t3, $t3, 0x10
    CHECK($t3, 0, 6)
    WAIT_TX(7)                              /* $F00D: the program's end */
    lw $t1, 0x18($t0)
    nop
    CHECK($t1, 0xF00D, 8)
    lw $t1, 0x20($t0)                       /* the DMA's end: CINTSTAT bit 0 too */
    nop
    andi $t1, $t1, 1
    CHECK($t1, 1, 9)
    LI($t1, SRAM + 0x40)
    lw $t3, 0($t1)                          /* PBD with the audio chip's register 5: the revision */
    nop
    CHECK($t3, 0x450A, 10)
    lw $t3, 4($t1)                          /* the DSP saw INTSTAT bit 5 */
    nop
    CHECK($t3, 0x55, 11)
    lw $t3, 8($t1)                          /* INTSTAT: 5 (HANDTX read), 7 (INTPOL), not 0 (cleared) */
    nop
    CHECK($t3, 0xA0, 12)
    lw $t3, 12($t1)                         /* COUNTER before and after 2048 clocks: 4 ticks of 512 (or 5) */
    lw $t6, 16($t1)
    nop
    subu $t6, $t6, $t3
    RANGE($t6, 3, 5, 13)
    lw $t3, 0($t4)                          /* the DMA: 24 bits sign-extended (MISCSR $48) */
    nop
    CHECK($t3, 0xFF800001, 14)
    lw $t3, 4($t4)
    nop
    CHECK($t3, 0x007FFFFF, 15)
    lw $t3, 8($t4)
    nop
    CHECK($t3, 0, 16)
    lw $t3, 12($t4)
    nop
    CHECK($t3, 0x00123456, 17)
    lw $t3, 16($t4)                         /* four words only */
    nop
    CHECK($t3, 0x55555555, 18)
    lw $t3, 0x14($t0)                       /* COUNTER from the CPU's side: it counts */
    LI($t5, 20000)
3:  addiu $t5, $t5, -1
    bne $t5, $zero, 3b
    nop
    lw $t6, 0x14($t0)
    nop
    subu $t6, $t6, $t3
    RANGE($t6, 10, 0x100000, 19)                 /* (the loop runs from the uncached PROM: slow) */
    ori $t1, $zero, 9
    sw $t1, 0x30($t0)                       /* MISCSR 9: held again */
    lw $t1, 0x30($t0)
    nop
    CHECK($t1, 9, 20)
    DONE

    .org 0x1000                             /* the DSP program's 64 words */
    .word 0x09F4A6
    .word 0x00ABCD
    .word 0x08F4A0
    .word 0x000000
    .word 0x08F4A2
    .word 0x007F00
    .word 0x08F4A4
    .word 0x004500
    .word 0x000000
    .word 0x084C24
    .word 0x5C7000
    .word 0x008010
    .word 0x08F4A4
    .word 0x006500
    .word 0x08F4A2
    .word 0x007FFF
    .word 0x08F4A4
    .word 0x006A04
    .word 0x08F4A4
    .word 0x002A04
    .word 0x08F4A4
    .word 0x006A04
    .word 0x09F4AC
    .word 0x000048
    .word 0x09F4A9
    .word 0x0000FF
    .word 0x09F4A0
    .word 0x000004
    .word 0x09F4A1
    .word 0x000000
    .word 0x09F4A2
    .word 0x000010
    .word 0x09F4A3
    .word 0x008020
    .word 0x09F4A4
    .word 0x000003
    .word 0x0AA8C0
    .word 0x00E024
    .word 0x09F4A8
    .word 0xFFFFFE
    .word 0x0AA8C5
    .word 0x00E028
    .word 0x2C5500
    .word 0x5C7000
    .word 0x008011
    .word 0x094C25
    .word 0x5C7000
    .word 0x008013
    .word 0x0600A4
    .word 0x000000
    .word 0x094C25
    .word 0x5C7000
    .word 0x008014
    .word 0x09F4AB
    .word 0x000000
    .word 0x09F4AB
    .word 0x000080
    .word 0x094C28
    .word 0x5C7000
    .word 0x008012
    .word 0x09F4A6
    .word 0x00F00D
    .word 0x0AF080
    .word 0x00E03E
