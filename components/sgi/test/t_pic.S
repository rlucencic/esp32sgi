/* The PIC's registers, the board revision, absent devices (reads: bus
 * errors; an empty graphics slot: all ones), the bus error interrupt taken
 * and cleared, the SYSRESET bit resetting the board (the DSP's SRAM, which
 * only power-on clears, carries the second pass's marker).
 */
#include "prom.h"
    .text
    VECTORS
irq:                                       /* the bus error interrupt: cleared at the PIC */
    addiu $t8, $t8, 1
    LI($k0, PIC_PARCLR)
    sw $zero, 0($k0)
    lui $k1, 0xBFA0
    lw $k1, 0($k1)
    nop
    IRET
    START
    LI($t0, DSP_SRAM)
    lw $t1, 0($t0)
    nop
    LI($t2, 0x00C0FFEE)
    beq $t1, $t2, after_reset
    nop
    CHECK($t1, 0, 1)                        /* (power-on: the SRAM clear) */
    LI($t0, PIC_CPUCTRL)
    lw $t1, 0($t0)
    nop
    CHECK($t1, 0x0002, 2)
    lw $t1, 4($t0)
    nop
    CHECK($t1, 0x57, 3)                     /* MODE */
    lw $t1, 8($t0)
    nop
    CHECK($t1, 0x80, 4)                     /* SYSID: revision C, an FPU */
    LI($t1, 0x0C0F)
    sw $t1, 0($t0)
    WBFLUSH
    lw $t2, 0($t0)
    nop
    CHECK($t2, 0x0C0F, 5)
    lhu $t2, 2($t0)                         /* a word register's low half */
    nop
    CHECK($t2, 0x0C0F, 6)
    LI($t0, BOARD_REV)
    lw $t1, 0($t0)
    nop
    CHECK($t1, 0x8000, 7)
    /* absent: reads are bus errors */
    LI($t0, 0xBFA30000)                     /* the PIC: no register */
    lw $t1, 0($t0)
    nop
    CHECK($s4, 1, 8)
    LI($t0, 0xBF400000)                     /* GIO slot 0 */
    lw $t1, 0($t0)
    nop
    CHECK($s4, 2, 9)
    LI($t0, 0xBFC40000)                     /* past the PROM's 256 KB */
    lw $t1, 0($t0)
    nop
    CHECK($s4, 3, 10)
    LI($t0, 0xB0000000)                     /* VME */
    lw $t1, 0($t0)
    nop
    CHECK($s4, 4, 11)
    LI($t0, 0xBF3F0014)                     /* LG1: no board, all ones, no bus error */
    lw $t1, 0($t0)
    nop
    CHECK($t1, 0xFFFFFFFF, 12)
    CHECK($s4, 4, 13)
    /* a write to VME: the bus error interrupt, taken when enabled */
    LI($t0, 0xB0000000)
    sw $zero, 0($t0)
    WBFLUSH
    SR_OPEN(0x80)
    nop
    nop
    SR_QUIET
    CHECK($t8, 1, 14)
    mfc0 $t1, $13
    nop
    andi $t1, $t1, 0x8000
    CHECK($t1, 0, 15)
    /* SYSRESET: the board resets, the SRAM keeps the marker */
    LI($t0, DSP_SRAM)
    LI($t1, 0x00C0FFEE)
    sw $t1, 0($t0)
    LI($t0, PIC_MEMCFG0)
    LI($t1, 0x01000102)
    sw $t1, 0($t0)
    LI($t0, PIC_CPUCTRL)
    LI($t1, 0x0202)
    sw $t1, 0($t0)
    nop
    nop
    CHECK($zero, 1, 16)                     /* (never here: the reset came first) */
    DONE
after_reset:
    LI($t0, PIC_CPUCTRL)
    lw $t1, 0($t0)
    nop
    CHECK($t1, 0x0002, 17)
    LI($t0, PIC_MEMCFG0)
    lw $t1, 0($t0)
    nop
    CHECK($t1, 0x003F003F, 18)
    mfc0 $t1, $12
    nop
    LI($t2, 0x00400000)
    and $t1, $t1, $t2
    CHECK($t1, 0x00400000, 19)              /* BEV again */
    DONE
