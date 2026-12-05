/* INT2: the WD33C93A's interrupt (pending from its reset at power-on) in
 * local 0's status bit 2, reaching the CPU's Int1 (Cause IP3) only through
 * the mask; taken as an interrupt; the other registers; an address INT2
 * doesn't decode.
 */
#include "prom.h"
    .text
    VECTORS
irq:                                       /* Int1: read the WD's status (clears it) */
    addiu $t8, $t8, 1
    LI($k0, WD_ADDR)
    ori $k1, $zero, 0x17
    sb $k1, 0($k0)
    lbu $t7, 4($k0)
    IRET
    START
    LI($t0, INT2)
    lbu $t1, 3($t0)                         /* local 0 status: the SCSI chip's reset */
    nop
    andi $t1, $t1, 0x04
    CHECK($t1, 0x04, 1)
    mfc0 $t2, $13
    nop
    andi $t2, $t2, 0x0800
    CHECK($t2, 0, 2)                        /* masked */
    ori $t1, $zero, 0x04
    sb $t1, 7($t0)                          /* local 0 mask */
    WBFLUSH
    mfc0 $t2, $13
    nop
    andi $t2, $t2, 0x0800
    CHECK($t2, 0x0800, 3)
    lbu $t1, 7($t0)
    nop
    CHECK($t1, 0x04, 4)
    lw $t1, 4($t0)                          /* a byte register in every lane */
    nop
    CHECK($t1, 0x04040404, 5)
    /* the status read clears it */
    LI($t3, WD_ADDR)
    ori $t1, $zero, 0x17
    sb $t1, 0($t3)
    lbu $t4, 4($t3)
    nop
    CHECK($t4, 0x00, 6)                     /* "the WD33C93A has been reset" */
    lbu $t1, 3($t0)
    nop
    andi $t1, $t1, 0x04
    CHECK($t1, 0, 7)
    mfc0 $t2, $13
    nop
    andi $t2, $t2, 0x0800
    CHECK($t2, 0, 8)
    /* a Reset command with advanced features: its interrupt taken */
    sb $zero, 0($t3)                        /* own ID: EAF */
    ori $t1, $zero, 0x08
    sb $t1, 4($t3)
    ori $t1, $zero, 0x18
    sb $t1, 0($t3)
    sb $zero, 4($t3)                        /* command: Reset */
    SR_OPEN(0x08)
    LI($t5, 100000)
1:  bne $t8, $zero, 2f
    addiu $t5, $t5, -1
    bne $t5, $zero, 1b
    nop
2:  SR_QUIET
    CHECK($t8, 1, 9)
    CHECK($t7, 0x01, 10)
    /* local 1, the map registers */
    lbu $t1, 0xB($t0)
    nop
    CHECK($t1, 0, 11)
    ori $t1, $zero, 0x5A
    sb $t1, 0xF($t0)
    lbu $t1, 0xF($t0)
    nop
    CHECK($t1, 0x5A, 12)
    sb $zero, 0xF($t0)
    ori $t1, $zero, 0xA5
    sb $t1, 0x17($t0)
    lbu $t1, 0x17($t0)
    nop
    CHECK($t1, 0xA5, 13)
    lbu $t1, 0x13($t0)                      /* map status: nothing */
    nop
    CHECK($t1, 0, 14)
    lbu $t1, 0x2B($t0)                      /* 0x1FB801EB: no register */
    nop
    CHECK($s4, 1, 15)
    DONE
