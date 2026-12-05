/* The 8254 through INT2: counter 2 at 1 MHz divided by 10 clocks counter 0
 * (rate generator, 5: its OUT rises every 50 microseconds, Int3) and counter
 * 1 (free running: the time); five interrupts take ~250 microseconds;
 * the read-back status; mode 0 on counter 1 latching Int4; the timer clear
 * register; BCD counting; the WD33C93A's selection timeout (register x 80 /
 * 20 MHz ms) timed by counter 1 in milliseconds.
 */
#include "prom.h"
    .text
    VECTORS
irq:                                       /* Int3: count, clear timer 0 */
    addiu $t8, $t8, 1
    LI($k0, INT2_TCLEAR)
    ori $k1, $zero, 1
    sb $k1, 0($k0)
    lui $k1, 0xBFA0
    lw $k1, 0($k1)
    nop
    IRET
    START
    LI($t0, INT2)
    ori $t1, $zero, 0xB4                    /* counter 2: two bytes, mode 2: 10 */
    sb $t1, 0x3F($t0)
    ori $t1, $zero, 10
    sb $t1, 0x3B($t0)
    sb $zero, 0x3B($t0)
    ori $t1, $zero, 0x34                    /* counter 0: mode 2: 5 */
    sb $t1, 0x3F($t0)
    ori $t1, $zero, 5
    sb $t1, 0x33($t0)
    sb $zero, 0x33($t0)
    ori $t1, $zero, 0x74                    /* counter 1: mode 2: 65536 */
    sb $t1, 0x3F($t0)
    sb $zero, 0x37($t0)
    sb $zero, 0x37($t0)
    ori $t1, $zero, 3
    sb $t1, 0x23($t0)                       /* timer clear */
    /* counter 1's count now */
    ori $t1, $zero, 0x40                    /* latch counter 1 */
    sb $t1, 0x3F($t0)
    lbu $t2, 0x37($t0)
    lbu $t3, 0x37($t0)
    nop
    sll $t3, $t3, 8
    or $s0, $t2, $t3
    SR_OPEN(0x20)                           /* Int3 */
    LI($t5, 1000000)
1:  sltiu $t6, $t8, 5
    beq $t6, $zero, 2f
    addiu $t5, $t5, -1
    bne $t5, $zero, 1b
    nop
2:  SR_QUIET
    ori $t1, $zero, 0x40
    sb $t1, 0x3F($t0)
    lbu $t2, 0x37($t0)
    lbu $t3, 0x37($t0)
    nop
    sll $t3, $t3, 8
    or $t3, $t2, $t3
    subu $t4, $s0, $t3                      /* counts of 10 microseconds */
    andi $t4, $t4, 0xFFFF
    CHECK($t8, 5, 1)
    RANGE($t4, 20, 30, 2)
    /* read-back: counter 0's status */
    ori $t1, $zero, 0xE2
    sb $t1, 0x3F($t0)
    lbu $t1, 0x33($t0)
    nop
    andi $t1, $t1, 0x7F
    CHECK($t1, 0x34, 3)
    /* mode 0 on counter 1: OUT low until 3 + 1 pulses (40 microseconds), Int4 */
    ori $t1, $zero, 0x30                    /* counter 0: mode 0, stopped (its interrupts end) */
    sb $t1, 0x3F($t0)
    ori $t1, $zero, 3
    sb $t1, 0x23($t0)
    ori $t1, $zero, 0x70
    sb $t1, 0x3F($t0)
    ori $t1, $zero, 3
    sb $t1, 0x37($t0)
    sb $zero, 0x37($t0)
    mfc0 $t2, $13
    nop
    andi $t2, $t2, 0x4000
    CHECK($t2, 0, 4)
    LI($t5, 4000)                           /* well past 40 microseconds */
1:  bne $t5, $zero, 1b
    addiu $t5, $t5, -1
    mfc0 $t2, $13
    nop
    andi $t2, $t2, 0x4000
    CHECK($t2, 0x4000, 5)
    ori $t1, $zero, 2
    sb $t1, 0x23($t0)
    mfc0 $t2, $13
    nop
    andi $t2, $t2, 0x4000
    CHECK($t2, 0, 6)
    /* BCD: counter 1, mode 2, 1000 (BCD), its digits */
    ori $t1, $zero, 0x75
    sb $t1, 0x3F($t0)
    sb $zero, 0x37($t0)
    ori $t1, $zero, 0x10
    sb $t1, 0x37($t0)
    LI($t5, 200)
1:  bne $t5, $zero, 1b
    addiu $t5, $t5, -1
    ori $t1, $zero, 0x40
    sb $t1, 0x3F($t0)
    lbu $t2, 0x37($t0)
    lbu $t3, 0x37($t0)
    andi $t4, $t2, 0x0F
    sltiu $t4, $t4, 10
    andi $t6, $t2, 0xF0
    sltiu $t6, $t6, 0xA0
    and $t4, $t4, $t6
    CHECK($t4, 1, 7)
    andi $t3, $t3, 0xF0
    CHECK($t3, 0, 8)                        /* (below 1000: 0xxx) */
    /* milliseconds: counter 2 by 1000, counter 1 free running */
    ori $t1, $zero, 0xB4
    sb $t1, 0x3F($t0)
    ori $t1, $zero, 0xE8
    sb $t1, 0x3B($t0)
    ori $t1, $zero, 0x03
    sb $t1, 0x3B($t0)
    ori $t1, $zero, 0x74
    sb $t1, 0x3F($t0)
    sb $zero, 0x37($t0)
    sb $zero, 0x37($t0)
    LI($t5, 1000000)                        /* until the count is loaded (null count clear) */
1:  ori $t1, $zero, 0xE4                    /* read-back: counter 1's status */
    sb $t1, 0x3F($t0)
    lbu $t1, 0x37($t0)
    nop
    andi $t1, $t1, 0x40
    beq $t1, $zero, 2f
    addiu $t5, $t5, -1
    bne $t5, $zero, 1b
    nop
2:  LI($t3, WD_ADDR)
    ori $t1, $zero, 0x17                    /* the WD: its reset status read */
    sb $t1, 0($t3)
    lbu $t1, 4($t3)
    ori $t1, $zero, 0x02                    /* timeout period 5: 5 x 80 / 20 = 20 ms */
    sb $t1, 0($t3)
    ori $t1, $zero, 5
    sb $t1, 4($t3)
    ori $t1, $zero, 0x15                    /* destination 1 */
    sb $t1, 0($t3)
    ori $t1, $zero, 1
    sb $t1, 4($t3)
    ori $t1, $zero, 0x40
    sb $t1, 0x3F($t0)
    lbu $t1, 0x37($t0)
    lbu $t2, 0x37($t0)
    nop
    sll $t2, $t2, 8
    or $s0, $t1, $t2
    ori $t1, $zero, 0x18
    sb $t1, 0($t3)
    ori $t1, $zero, 0x07                    /* Select-Without-ATN */
    sb $t1, 4($t3)
    LI($t5, 10000000)
1:  lbu $t1, 0($t3)                         /* the auxiliary status: INT */
    nop
    andi $t1, $t1, 0x80
    bne $t1, $zero, 2f
    addiu $t5, $t5, -1
    bne $t5, $zero, 1b
    nop
2:  ori $t1, $zero, 0x40
    sb $t1, 0x3F($t0)
    lbu $t1, 0x37($t0)
    lbu $t2, 0x37($t0)
    nop
    sll $t2, $t2, 8
    or $t2, $t1, $t2
    subu $t4, $s0, $t2
    andi $t4, $t4, 0xFFFF
    RANGE($t4, 19, 21, 9)
    ori $t1, $zero, 0x17
    sb $t1, 0($t3)
    lbu $t1, 4($t3)
    nop
    CHECK($t1, 0x42, 10)                    /* a selection timeout */
    DONE
