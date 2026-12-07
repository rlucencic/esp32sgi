/*
 * The Seeq 8003 with HPC1.5's Ethernet channels, set up as IRIX 5.3's
 * if_ec2 does (station 08:00:69:12:34:56):
 * - a 60-byte broadcast sent through one descriptor (end of packet,
 *   interrupt, end of chain), the Seeq's transmit interrupts all on as
 *   IRIX has them: machine_test gets its bytes; the channel stopped, the
 *   Seeq's transmit status (sent) in 0x34 bits 23:16 and its own register
 *   already read by the HPC, the current descriptor register at it, the
 *   interrupt through INT2's local 0 bit 3 until 0x3C's bit 1 is cleared
 *   (nothing else holds it);
 * - a receive ring of two 1586-byte buffers (bit 31: the HPC's; the second
 *   the chain's end). machine_test answers the broadcast with a frame for
 *   another station (dropped), a 42-byte broadcast (padded to 60) and a
 *   100-byte frame for the station, then one more (no buffer: offered again
 *   later). Each buffer: two bytes skipped, the frame, the status byte
 *   (good, end of frame); its descriptor's bit 31 cleared and its count what
 *   was left; the channel stopped at the chain's end, 0x54 the last buffer
 *   filled, 0x50 the next, 0x38 bits 15:8 the receive status; the interrupt;
 * - the receiver off (match mode 0): a broadcast dropped, the buffer left.
 */
#include "prom.h"
#define HPC             0xBFB80000
    .text
    VECTORS
    NO_IRQ
    START
    LI($t0, PIC_MEMCFG0)                    /* memory: bank 0 (8 MB) at 0, bank 1 at 8 MB */
    LI($t1, 0x01000102)
    sw $t1, 0($t0)
    LI($t0, HPC)
    ori $t1, $zero, 7                       /* the chip and both channels reset, then running */
    sw $t1, 0x3C($t0)
    ori $t1, $zero, 4
    sw $t1, 0x3C($t0)
    ori $t1, $zero, 0x08                    /* the station address */
    sb $t1, 0x103($t0)
    sb $zero, 0x107($t0)
    ori $t1, $zero, 0x69
    sb $t1, 0x10B($t0)
    ori $t1, $zero, 0x12
    sb $t1, 0x10F($t0)
    ori $t1, $zero, 0x34
    sb $t1, 0x113($t0)
    ori $t1, $zero, 0x56
    sb $t1, 0x117($t0)
    ori $t1, $zero, 0xBE                    /* receive: station or broadcast, interrupts */
    sb $t1, 0x11B($t0)
    ori $t1, $zero, 0x0F                    /* transmit: every interrupt (IRIX's 8003 setting) */
    sb $t1, 0x11F($t0)
    /* the receive ring at 0x10000: buffers at 0x20000 and 0x20800 */
    LI($t2, 0xA0010000)
    LI($t1, 0x80000632)
    sw $t1, 0($t2)
    LI($t1, 0x00020000)
    sw $t1, 4($t2)
    LI($t1, 0x00010010)
    sw $t1, 8($t2)
    LI($t1, 0x80000632)
    sw $t1, 16($t2)
    LI($t1, 0x80020800)
    sw $t1, 20($t2)
    LI($t1, 0x00010000)
    sw $t1, 24($t2)
    /* the frame at 0x30000: byte i is i, then the header */
    LI($t2, 0xA0030000)
    move $t3, $zero
1:  addu $t4, $t2, $t3
    sb $t3, 0($t4)
    addiu $t3, $t3, 1
    slti $t4, $t3, 60
    bne $t4, $zero, 1b
    nop
    ori $t1, $zero, 0xFF
    sb $t1, 0($t2)
    sb $t1, 1($t2)
    sb $t1, 2($t2)
    sb $t1, 3($t2)
    sb $t1, 4($t2)
    sb $t1, 5($t2)
    ori $t1, $zero, 0x08
    sb $t1, 6($t2)
    sb $zero, 7($t2)
    ori $t1, $zero, 0x69
    sb $t1, 8($t2)
    ori $t1, $zero, 0x12
    sb $t1, 9($t2)
    ori $t1, $zero, 0x34
    sb $t1, 10($t2)
    ori $t1, $zero, 0x56
    sb $t1, 11($t2)
    ori $t1, $zero, 0x08
    sb $t1, 12($t2)
    ori $t1, $zero, 0x06
    sb $t1, 13($t2)
    /* its descriptor at 0x10100 */
    LI($t2, 0xA0010100)
    LI($t1, 0x8000803C)                     /* end of packet, interrupt, 60 bytes */
    sw $t1, 0($t2)
    LI($t1, 0x80030000)                     /* the chain's end */
    sw $t1, 4($t2)
    sw $zero, 8($t2)
    WBFLUSH
    LI($t1, 0x00010000)                     /* receive on */
    sw $t1, 0x50($t0)
    ori $t1, $zero, 0x4000
    sw $t1, 0x38($t0)
    LI($t1, 0x00010100)                     /* send */
    sw $t1, 0x10($t0)
    sw $t1, 0x20($t0)
    sw $t1, 0x24($t0)
    LI($t1, 0x00400000)
    sw $t1, 0x34($t0)
    lw $t2, 0x34($t0)
    nop
    CHECK($t2, 0x00080000, 1)               /* stopped, sent */
    LI($t3, INT2)
    lbu $t2, 3($t3)
    nop
    andi $t2, $t2, 0x08
    CHECK($t2, 0x08, 2)                     /* the interrupt */
    lw $t2, 0x3C($t0)
    nop
    andi $t2, $t2, 0x02
    CHECK($t2, 0x02, 3)
    lw $t2, 0x20($t0)
    nop
    CHECK($t2, 0x00010100, 4)               /* the last descriptor done */
    ori $t1, $zero, 6                       /* the interrupt cleared (the Seeq's status unread by the CPU) */
    sw $t1, 0x3C($t0)
    lbu $t2, 3($t3)
    nop
    andi $t2, $t2, 0x08
    CHECK($t2, 0, 6)
    lbu $t2, 0x11F($t0)                     /* the Seeq's transmit status: read by the HPC already */
    nop
    CHECK($t2, 0x88, 5)
    /* the answers: wait for the second buffer */
    LI($t2, 0xA0010000)
    LI($t5, 2000000)
2:  lw $t1, 16($t2)
    nop
    bgez $t1, 3f
    addiu $t5, $t5, -1
    bne $t5, $zero, 2b
    nop
3:  lw $t1, 0($t2)
    nop
    CHECK($t1, 1523, 7)                     /* 1586 - (2 + 60 + 1), bit 31 cleared */
    lw $t1, 16($t2)
    nop
    CHECK($t1, 1483, 8)                     /* 1586 - (2 + 100 + 1) */
    lw $t1, 4($t2)
    nop
    CHECK($t1, 0x00020000, 9)               /* (the buffer word as it was) */
    LI($t2, 0xA0020000)                     /* the broadcast, padded */
    lhu $t1, 0($t2)
    nop
    CHECK($t1, 0, 10)
    lbu $t1, 2($t2)
    nop
    CHECK($t1, 0xFF, 11)
    lhu $t1, 14($t2)
    nop
    CHECK($t1, 0x0806, 12)
    lbu $t1, 43($t2)
    nop
    CHECK($t1, 41, 13)                      /* its last byte */
    lbu $t1, 44($t2)
    nop
    CHECK($t1, 0, 14)                       /* the padding */
    lbu $t1, 61($t2)
    nop
    CHECK($t1, 0, 15)
    lbu $t1, 62($t2)
    nop
    CHECK($t1, 0x30, 16)                    /* the status: good, end of frame */
    LI($t2, 0xA0020800)                     /* the frame for the station */
    lbu $t1, 2($t2)
    nop
    CHECK($t1, 0x08, 17)
    lbu $t1, 7($t2)
    nop
    CHECK($t1, 0x56, 18)
    lbu $t1, 101($t2)
    nop
    CHECK($t1, 41, 19)                      /* (99 * 3) & 0xFF */
    lbu $t1, 102($t2)
    nop
    CHECK($t1, 0x30, 20)
    lw $t2, 0x38($t0)
    nop
    CHECK($t2, 0x3000, 21)                  /* stopped at the chain's end, the status */
    lw $t2, 0x54($t0)
    nop
    CHECK($t2, 0x00010010, 22)
    lw $t2, 0x50($t0)
    nop
    CHECK($t2, 0x00010000, 23)
    lw $t2, 0x48($t0)
    nop
    CHECK($t2, 1483, 24)
    lbu $t2, 3($t3)
    nop
    andi $t2, $t2, 0x08
    CHECK($t2, 0x08, 25)                    /* the receive interrupt */
    lbu $t2, 0x11B($t0)                     /* the Seeq's receive status: read by the HPC already */
    nop
    CHECK($t2, 0xB0, 26)
    ori $t1, $zero, 6
    sw $t1, 0x3C($t0)
    lbu $t2, 3($t3)
    nop
    andi $t2, $t2, 0x08
    CHECK($t2, 0, 27)
    /* the receiver off (match mode 0), a buffer again, the frame sent again:
       machine_test's broadcast is dropped */
    ori $t1, $zero, 0x3E
    sb $t1, 0x11B($t0)
    LI($t2, 0xA0010000)
    LI($t1, 0x80000632)
    sw $t1, 0($t2)
    LI($t1, 0x80020000)
    sw $t1, 4($t2)
    WBFLUSH
    LI($t1, 0x00010000)
    sw $t1, 0x50($t0)
    ori $t1, $zero, 0x4000
    sw $t1, 0x38($t0)
    LI($t1, 0x00010100)
    sw $t1, 0x10($t0)
    LI($t1, 0x00400000)
    sw $t1, 0x34($t0)
    LI($t5, 200000)                         /* (several of machine_test's slices) */
4:  addiu $t5, $t5, -1
    bne $t5, $zero, 4b
    nop
    lw $t1, 0($t2)
    nop
    CHECK($t1, 0x80000632, 28)              /* not filled */
    DONE
