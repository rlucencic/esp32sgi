/* The PIC's memory banks (run with 8 + 8 MB): no memory before MEMCFG is
 * written (a read is a bus error), the PROM's sizing (a bank's window
 * larger than its SIMMs shows them again at their size, not before), an
 * empty bank reads the bus's last word (no bus error), banks placed where
 * MEMCFG says, a write nothing answers raises the bus error interrupt
 * until the parity clear register is written, byte and halfword lanes
 * (big-endian), cached and uncached views of the same word.
 */
#include "prom.h"
    .text
    VECTORS
    NO_IRQ
    START
    /* power-on: no bank mapped, a read is a bus error */
    LI($t0, 0xA0000000)
    lw $t1, 0($t0)
    nop
    CHECK($s4, 1, 1)
    andi $t1, $s3, 0x7C
    CHECK($t1, 7 << 2, 2)                   /* DBE */
    LI($t0, PIC_MEMCFG0)
    lw $t1, 0($t0)
    nop
    CHECK($t1, 0x003F003F, 3)
    /* the PROM's first configuration: 64 MB windows at 0, 64, 128, 192 MB */
    LI($t1, 0x0F000F10)
    sw $t1, 0($t0)
    LI($t1, 0x0F200F30)
    sw $t1, 4($t0)
    WBFLUSH
    lw $t2, 0($t0)
    nop
    CHECK($t2, 0x0F000F10, 4)
    /* bank 0 (8 MB): not mirrored at 4 MB, mirrored at 8 */
    LI($t0, 0xA0000000)
    LI($t1, 0x3366CC99)
    sw $t1, 0($t0)
    LI($t2, 0x11111111)
    LI($t3, 0xA0400000)
    sw $t2, 0($t3)
    lw $t4, 0($t0)
    nop
    CHECK($t4, 0x3366CC99, 5)
    LI($t2, 0xCC993366)
    LI($t3, 0xA0800000)
    sw $t2, 0($t3)
    lw $t4, 0($t0)
    nop
    CHECK($t4, 0xCC993366, 6)
    LI($t3, 0xA1C00000)                     /* 28 MB: 4 MB into the third mirror */
    lw $t4, 0($t3)
    nop
    CHECK($t4, 0x11111111, 7)
    /* bank 1 at 64 MB, its own memory */
    LI($t3, 0xA4000000)
    LI($t2, 0x55555555)
    sw $t2, 0($t3)
    lw $t4, 0($t3)
    nop
    CHECK($t4, 0x55555555, 8)
    lw $t4, 0($t0)
    nop
    CHECK($t4, 0xCC993366, 9)
    /* bank 2 (no SIMMs): the bus's last word, no bus error */
    LI($t3, 0xA8000000)
    LI($t2, 0x3366CC99)
    sw $t2, 0($t3)
    sw $zero, 4($t3)
    sw $zero, 8($t3)
    lw $t4, 0($t3)
    nop
    CHECK($t4, 0, 10)
    CHECK($s4, 1, 11)
    /* banks 2 and 3 off: 128 MB answers nothing */
    LI($t0, PIC_MEMCFG1)
    LI($t1, 0x003F003F)
    sw $t1, 0($t0)
    WBFLUSH
    lw $t4, 0($t3)
    nop
    CHECK($s4, 2, 12)
    mfc0 $t5, $13
    nop
    andi $t5, $t5, 0x8000
    CHECK($t5, 0, 13)
    sw $zero, 0($t3)                        /* a write: the PIC's interrupt (Int5) */
    WBFLUSH
    mfc0 $t5, $13
    nop
    andi $t5, $t5, 0x8000
    CHECK($t5, 0x8000, 14)
    LI($t0, PIC_PARCLR)
    sw $zero, 0($t0)
    WBFLUSH
    mfc0 $t5, $13
    nop
    andi $t5, $t5, 0x8000
    CHECK($t5, 0, 15)
    /* the PROM's final layout: 8 MB at 0, 8 MB at 8 MB */
    LI($t0, PIC_MEMCFG0)
    LI($t1, 0x01000102)
    sw $t1, 0($t0)
    WBFLUSH
    LI($t0, 0xA0000000)
    LI($t1, 0xA0800000)
    LI($t2, 0x12345678)
    sw $t2, 0($t0)
    LI($t2, 0x9ABCDEF0)
    sw $t2, 0($t1)
    lw $t4, 0($t0)
    nop
    CHECK($t4, 0x12345678, 16)
    lw $t4, 0($t1)                          /* (bank 1: the word written at 64 MB before) */
    nop
    CHECK($t4, 0x9ABCDEF0, 17)
    LI($t1, 0xA0FFFFFC)                     /* 16 MB - 4: bank 1's last word */
    sw $t2, 0($t1)
    LI($t1, 0xA1000000)                     /* 16 MB: nothing */
    lw $t4, 0($t1)
    nop
    CHECK($s4, 3, 18)
    /* lanes */
    lbu $t4, 0($t0)
    nop
    CHECK($t4, 0x12, 19)
    lhu $t4, 2($t0)
    nop
    CHECK($t4, 0x5678, 20)
    LI($t1, 0xAB)
    sb $t1, 1($t0)
    lw $t4, 0($t0)
    nop
    CHECK($t4, 0x12AB5678, 21)
    /* the same word through kseg0 (cached) */
    LI($t1, 0x80000000)
    lw $t4, 0($t1)
    nop
    CHECK($t4, 0x12AB5678, 22)
    LI($t1, 0x80000000)
    LI($t2, 0x0BADCAFE)
    sw $t2, 0($t1)                          /* (write-through) */
    lw $t4, 0($t0)
    nop
    CHECK($t4, 0x0BADCAFE, 23)
    DONE
