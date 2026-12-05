/*
 * The WD33C93A with HPC1.5's SCSI DMA channel, a disk at ID 1 (machine_test
 * attaches it: byte n of block b is (b + n) & 0xFF):
 * - the channel's reset bit resets the WD33C93A (INT, status 0);
 * - READ(10) of block 2 by Select-With-ATN-And-Transfer into a chain of two
 *   descriptors (100 bytes, then 412 with the end of the chain): the bytes
 *   in memory, the channel stopped at the chain's end with its count 0, the
 *   WD's interrupt through INT2's local 0 bit 2, status 0x16, GOOD;
 * - WRITE(10) of block 3 from memory with the channel started after the
 *   command (the WD waits for it): machine_test checks the image.
 */
#include "prom.h"
#define HPC_SCSI_BC     0xBFB80088
#define HPC_SCSI_CBP    0xBFB8008C
#define HPC_SCSI_NDBP   0xBFB80090
#define HPC_SCSI_CTL    0xBFB80094
/* WD register r := v ($t3 = WD_ADDR) */
#define WDSET(r, v)     ori $t1, $zero, r; sb $t1, 0($t3); ori $t1, $zero, v; sb $t1, 4($t3)
#define WDGET(r, d)     ori $t1, $zero, r; sb $t1, 0($t3); lbu d, 4($t3); nop
/* Waits for the WD's INT in its auxiliary status (or gives up) */
#define WDWAIT          LI($t5, 1000000); 1: lbu $t1, 0($t3); nop; andi $t1, $t1, 0x80; bne $t1, $zero, 2f; \
                        addiu $t5, $t5, -1; bne $t5, $zero, 1b; nop; 2:
    .text
    VECTORS
    NO_IRQ
    START
    LI($t0, PIC_MEMCFG0)                    /* memory: bank 0 (8 MB) at 0, bank 1 at 8 MB */
    LI($t1, 0x01000102)
    sw $t1, 0($t0)
    LI($t3, WD_ADDR)
    LI($t0, HPC_SCSI_CTL)
    ori $t1, $zero, 1                       /* the channel's reset: the WD's too */
    sw $t1, 0($t0)
    sw $zero, 0($t0)
    WDWAIT
    lbu $t2, 0($t3)
    nop
    andi $t2, $t2, 0x80
    CHECK($t2, 0x80, 1)                     /* INT after the reset */
    WDGET(0x17, $t2)
    CHECK($t2, 0x00, 2)
    WDSET(0x00, 0x88)                       /* own ID: EAF, 16-20 MHz */
    WDSET(0x18, 0x00)                       /* Reset */
    WDWAIT
    WDGET(0x17, $t2)
    CHECK($t2, 0x01, 3)
    WDSET(0x16, 0x80)
    WDSET(0x01, 0x28)                       /* burst DMA, EDI */
    WDSET(0x02, 8)
    /* the descriptors at 0x10000: 100 bytes at 0x20000, then 412 at 0x20064 (end) */
    LI($t0, 0xA0010000)
    ori $t1, $zero, 100
    sw $t1, 0($t0)
    LI($t1, 0x00020000)
    sw $t1, 4($t0)
    LI($t1, 0x00010010)
    sw $t1, 8($t0)
    ori $t1, $zero, 412
    sw $t1, 16($t0)
    LI($t1, 0x80020064)
    sw $t1, 20($t0)
    sw $zero, 24($t0)
    WBFLUSH
    LI($t0, HPC_SCSI_NDBP)
    LI($t1, 0x00010000)
    sw $t1, 0($t0)
    LI($t0, HPC_SCSI_BC)
    lw $t2, 0($t0)                          /* the first descriptor loaded */
    nop
    CHECK($t2, 100, 4)
    LI($t0, HPC_SCSI_CTL)
    ori $t1, $zero, 0x90                    /* active, to memory */
    sw $t1, 0($t0)
    /* READ(10) block 2, one block */
    WDSET(0x12, 0)
    WDSET(0x13, 2)
    WDSET(0x14, 0)
    WDSET(0x03, 0x28)
    WDSET(0x04, 0)
    WDSET(0x05, 0)
    WDSET(0x06, 0)
    WDSET(0x07, 0)
    WDSET(0x08, 2)
    WDSET(0x09, 0)
    WDSET(0x0A, 0)
    WDSET(0x0B, 1)
    WDSET(0x0C, 0)
    WDSET(0x10, 0)
    WDSET(0x15, 0x41)
    WDSET(0x0F, 0)
    WDSET(0x18, 0x08)
    LI($t0, INT2)                           /* INT2's local 0: bit 2, the SCSI chip */
    LI($t5, 1000000)
1:  lbu $t1, 3($t0)
    nop
    andi $t1, $t1, 0x04
    bne $t1, $zero, 2f
    addiu $t5, $t5, -1
    bne $t5, $zero, 1b
    nop
2:  CHECK($t1, 0x04, 5)
    WDGET(0x17, $t2)
    CHECK($t2, 0x16, 6)
    WDGET(0x0F, $t2)
    CHECK($t2, 0x00, 7)                     /* GOOD */
    lbu $t2, 3($t0)
    nop
    andi $t2, $t2, 0x04
    CHECK($t2, 0, 8)                        /* the status read cleared it */
    LI($t0, 0xA0020000)
    lbu $t2, 0($t0)
    nop
    CHECK($t2, 2, 9)
    lbu $t2, 99($t0)
    nop
    CHECK($t2, 101, 10)
    lbu $t2, 100($t0)                       /* the second descriptor's first */
    nop
    CHECK($t2, 102, 11)
    lbu $t2, 511($t0)
    nop
    CHECK($t2, 1, 12)
    lbu $t2, 512($t0)                       /* past the chain: untouched */
    nop
    CHECK($t2, 0, 13)
    LI($t0, HPC_SCSI_CTL)
    lw $t2, 0($t0)
    nop
    andi $t2, $t2, 0x80
    CHECK($t2, 0, 14)                       /* stopped at the end of the chain */
    LI($t0, HPC_SCSI_BC)
    lw $t2, 0($t0)
    nop
    CHECK($t2, 0, 15)
    LI($t0, HPC_SCSI_CBP)
    lw $t2, 0($t0)
    nop
    CHECK($t2, 0x80020200, 16)              /* the buffer pointer past the last byte, the end bit kept */
    /* WRITE(10) block 3 from 0x30000: bytes 0x5A ^ n */
    LI($t0, 0xA0030000)
    or $t2, $zero, $zero
1:  xori $t1, $t2, 0x5A
    addu $t4, $t0, $t2
    sb $t1, 0($t4)
    addiu $t2, $t2, 1
    sltiu $t1, $t2, 512
    bne $t1, $zero, 1b
    nop
    LI($t0, 0xA0010000)
    ori $t1, $zero, 512
    sw $t1, 0($t0)
    LI($t1, 0x80030000)
    sw $t1, 4($t0)
    sw $zero, 8($t0)
    WBFLUSH
    LI($t0, HPC_SCSI_NDBP)
    LI($t1, 0x00010000)
    sw $t1, 0($t0)
    WDSET(0x12, 0)
    WDSET(0x13, 2)
    WDSET(0x14, 0)
    WDSET(0x03, 0x2A)
    WDSET(0x08, 3)
    WDSET(0x10, 0)
    WDSET(0x15, 0x01)
    WDSET(0x18, 0x08)
    LI($t5, 2000)                           /* a while: the WD waits for the channel */
1:  addiu $t5, $t5, -1
    bne $t5, $zero, 1b
    nop
    lbu $t2, 0($t3)
    nop
    andi $t2, $t2, 0xA0
    CHECK($t2, 0x20, 17)                    /* BSY, no INT */
    LI($t0, HPC_SCSI_CTL)
    ori $t1, $zero, 0x80                    /* active, to the device */
    sw $t1, 0($t0)
    WDWAIT
    WDGET(0x17, $t2)
    CHECK($t2, 0x16, 18)
    WDGET(0x0F, $t2)
    CHECK($t2, 0x00, 19)
    DONE
