/*
 * Test PROMs for the IP12 machine (machine_test.c runs them as the boot
 * PROM): the CPU starts at 0xBFC00000, kernel mode, BEV, interrupts off;
 * its registers are 0 from power-on. Assembled at 0 without a linker
 * (llvm-mc, MIPS I, noreorder): code reaches labels by branches, absolute
 * addresses are numbers.
 *
 * $s6 counts the checks, $s7 the failed ones, $s5 holds the last failed
 * one's number. A test ends with DONE (BREAK: the harness stops there).
 * The general exception vector (0xBFC00180, BEV) counts exceptions in $s4
 * and keeps the last Cause in $s3 and BadVAddr in $s1, then resumes after
 * the instruction (never in a delay slot); interrupts go to the test's
 * `irq:` (at 0x300, between VECTORS and START, ending with IRET).
 */
#define LI(r, v)        lui r, (((v) >> 16) & 0xFFFF); ori r, r, ((v) & 0xFFFF)
#define CHECK(r, v, id) LI($k1, v); beq r, $k1, 98f; nop; addiu $s7, $s7, 1; ori $s5, $zero, id; 98: addiu $s6, $s6, 1
/* lo <= r <= hi, unsigned */
#define RANGE(r, lo, hi, id) LI($k1, lo); sltu $k1, r, $k1; bne $k1, $zero, 97f; nop; LI($k1, hi); \
                        sltu $k1, $k1, r; beq $k1, $zero, 98f; nop; 97: addiu $s7, $s7, 1; ori $s5, $zero, id; \
                        98: addiu $s6, $s6, 1
#define DONE            break 1; nop
#define RFE             .word 0x42000010
/* Back from an interrupt to the instruction it came before */
#define IRET            mfc0 $k0, $14; nop; jr $k0; RFE
/* Status: CP0 usable, BEV kept, IEc and these interrupt masks (IM bits 15:8) */
#define SR_OPEN(im)     LI($t9, 0x10400001 | ((im) << 8)); mtc0 $t9, $12; nop
#define SR_QUIET        LI($t9, 0x10400000); mtc0 $t9, $12; nop
/* An uncached read of CPU control: the write buffer drained (wbflush) */
#define WBFLUSH         lui $k1, 0xBFA0; lw $k1, 0($k1); nop

/* The vectors: a branch over them, the exception handler; then the test's
 * irq: at 0x300; then START
 */
#define VECTORS \
        b start; nop; \
        .org 0x180; \
        mfc0 $k0, $13; nop; \
        andi $k1, $k0, 0x7C; \
        beq $k1, $zero, irq; nop; \
        addiu $s4, $s4, 1; or $s3, $k0, $zero; mfc0 $s1, $8; \
        mfc0 $k0, $14; nop; addiu $k0, $k0, 4; jr $k0; RFE; \
        .org 0x300
#define NO_IRQ          irq: b irq; nop
#define START           .org 0x800; start:

/* The machine (kseg1) */
#define PIC             0xBFA00000
#define PIC_CPUCTRL     0xBFA00000
#define PIC_MODE        0xBFA00004
#define PIC_SYSID       0xBFA00008
#define PIC_MEMCFG0     0xBFA10000
#define PIC_MEMCFG1     0xBFA10004
#define PIC_PARCLR      0xBFA10210
#define BOARD_REV       0xBFBD0000
#define INT2            0xBFB801C0      /* + 3 local 0 status, 7 its mask, B local 1, F its mask */
#define INT2_TCLEAR     0xBFB801E3
#define PIT_C0          0xBFB801F3
#define PIT_C1          0xBFB801F7
#define PIT_C2          0xBFB801FB
#define PIT_CW          0xBFB801FF
#define WD_ADDR         0xBFB80122
#define WD_DATA         0xBFB80126
#define DSP_SRAM        0xBFBE0000
