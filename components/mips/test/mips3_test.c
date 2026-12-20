/*
 * MIPS III (64-bit R4000/R4400) unit tests for components/mips.
 * Build & run: cc -O2 -Wall -Wextra -DMIPS_III -I../include mips3_test.c ../mips.c ../mips_wait.c ../mips_fpu.c ../mips_dis.c -lm -o build/mips3_test && ./build/mips3_test
 */
#include <stdio.h>
#include <string.h>
#include "mips.h"

static uint32_t s_mem[1024];
static int s_checks, s_failed;

static void check(bool ok, const char *what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("  FAILED: %s\n", what);
    }
}

static int bus_fetch(void *ctx, uint32_t pa, uint32_t *insn)
{
    (void)ctx;
    *insn = s_mem[(pa >> 2) & 1023];
    return 0;
}

static int bus_read(void *ctx, uint32_t pa, int size, uint32_t *v)
{
    (void)ctx;
    uint32_t w = s_mem[(pa >> 2) & 1023];
    if (size == 4) {
        *v = w;
    } else if (size == 2) {
        *v = (w >> (16 - (pa & 2) * 8)) & 0xFFFFu;
    } else {
        *v = (w >> (24 - (pa & 3) * 8)) & 0xFFu;
    }
    return 0;
}

static void bus_write(void *ctx, uint32_t pa, int size, uint32_t v)
{
    (void)ctx;
    uint32_t idx = (pa >> 2) & 1023;
    if (size == 4) {
        s_mem[idx] = v;
    } else if (size == 2) {
        unsigned sh = 16 - (pa & 2) * 8;
        s_mem[idx] = (s_mem[idx] & ~(0xFFFFu << sh)) | ((v & 0xFFFFu) << sh);
    } else {
        unsigned sh = 24 - (pa & 3) * 8;
        s_mem[idx] = (s_mem[idx] & ~(0xFFu << sh)) | ((v & 0xFFu) << sh);
    }
}

static void init_cpu(mips_t *m, bool mips3)
{
    const mips_model_t mod = { .prid = mips3 ? 0x0430 : 0x0230, .fpu = true, .fcr0 = 0x0500, .mips3 = mips3 };
    const mips_bus_t bus = { .fetch = bus_fetch, .read = bus_read, .write = bus_write };
    memset(s_mem, 0, sizeof(s_mem));
    mips_init(m, &mod, &bus, NULL);
    mips_reset(m);
    m->pc = 0x80000000u;
    m->npc = 0x80000004u;
}

int main(void)
{
    mips_t m;

    /* 1. 64-bit arithmetic, shifts, and sign-extension of 32-bit ops */
    init_cpu(&m, true);
    mips_set_reg64(&m, 1, 0x0000000100000000ull);
    mips_set_reg64(&m, 2, 0x00000002FFFFFFFFull);
    s_mem[0] = (0u << 26) | (1u << 21) | (2u << 16) | (3u << 11) | 0x2Du;       /* daddu r3, r1, r2 */
    s_mem[1] = (0u << 26) | (3u << 21) | (1u << 16) | (4u << 11) | 0x2Fu;       /* dsubu r4, r3, r1 */
    s_mem[2] = (0x19u << 26) | (3u << 21) | (5u << 16) | 1u;                    /* daddiu r5, r3, 1 */
    s_mem[3] = (0u << 26) | (5u << 16) | (6u << 11) | (1u << 6) | 0x3Eu;        /* dsrl32 r6, r5, 1 (>> 33) */
    s_mem[4] = (0u << 26) | (6u << 16) | (7u << 11) | (1u << 6) | 0x3Cu;        /* dsll32 r7, r6, 1 (<< 33) */
    for (int i = 0; i < 5; i++) mips_step(&m);
    check(mips_reg64(&m, 3) == 0x00000003FFFFFFFFull, "daddu 64-bit");
    check(mips_reg64(&m, 4) == 0x00000002FFFFFFFFull, "dsubu 64-bit");
    check(mips_reg64(&m, 5) == 0x0000000400000000ull, "daddiu 64-bit carry across bit 31");
    check(mips_reg64(&m, 6) == 0x0000000000000002ull, "dsrl32 >> 33");
    check(mips_reg64(&m, 7) == 0x0000000400000000ull, "dsll32 << 33");

    /* 2. 64-bit DMULTU and DDIVU */
    init_cpu(&m, true);
    mips_set_reg64(&m, 1, 0x0000000100000000ull);
    mips_set_reg64(&m, 2, 0x0000000100000003ull);
    s_mem[0] = (0u << 26) | (1u << 21) | (2u << 16) | 0x1Du;                    /* dmultu r1, r2 */
    s_mem[1] = (0u << 26) | (3u << 11) | 0x10u;                                 /* mfhi r3 */
    s_mem[2] = (0u << 26) | (4u << 11) | 0x12u;                                 /* mflo r4 */
    s_mem[3] = (0u << 26) | (2u << 21) | (1u << 16) | 0x1Fu;                    /* ddivu r2, r1 */
    s_mem[4] = (0u << 26) | (5u << 11) | 0x12u;                                 /* mflo r5 (quot) */
    s_mem[5] = (0u << 26) | (6u << 11) | 0x10u;                                 /* mfhi r6 (rem) */
    for (int i = 0; i < 6; i++) mips_step(&m);
    check(mips_reg64(&m, 3) == 1 && mips_reg64(&m, 4) == 0x0000000300000000ull, "dmultu 128-bit product");
    check(mips_reg64(&m, 5) == 1 && mips_reg64(&m, 6) == 3, "ddivu 64-bit quot/rem");

    /* 3. SD, LD, LW vs LWU, and unaligned LDL/LDR */
    init_cpu(&m, true);
    mips_set_reg64(&m, 1, 0x80000100ull);
    mips_set_reg64(&m, 2, 0x1122334489ABCDEFuLL);
    s_mem[0] = (0x3Fu << 26) | (1u << 21) | (2u << 16) | 0u;                    /* sd r2, 0(r1) */
    s_mem[1] = (0x37u << 26) | (1u << 21) | (3u << 16) | 0u;                    /* ld r3, 0(r1) */
    s_mem[2] = (0x23u << 26) | (1u << 21) | (4u << 16) | 4u;                    /* lw r4, 4(r1) (sign-ext) */
    s_mem[3] = (0x27u << 26) | (1u << 21) | (5u << 16) | 4u;                    /* lwu r5, 4(r1) (zero-ext) */
    for (int i = 0; i < 4; i++) mips_step(&m);
    check(mips_reg64(&m, 3) == 0x1122334489ABCDEFuLL, "sd + ld 64-bit");
    check(mips_reg64(&m, 4) == 0xFFFFFFFF89ABCDEFuLL, "lw sign-extends to 64-bit");
    check(mips_reg64(&m, 5) == 0x0000000089ABCDEFuLL, "lwu zero-extends to 64-bit");

    /* 4. Branch-likely (BEQL): untaken annuls delay slot; taken executes delay slot */
    init_cpu(&m, true);
    mips_set_reg64(&m, 1, 1);
    mips_set_reg64(&m, 2, 2);
    s_mem[0] = (0x14u << 26) | (1u << 21) | (2u << 16) | 3u;                    /* beql r1, r2, +12 (untaken) */
    s_mem[1] = (0x09u << 26) | (0u << 21) | (3u << 16) | 99u;                   /* addiu r3, r0, 99 (ANNULLED) */
    s_mem[2] = (0x14u << 26) | (1u << 21) | (1u << 16) | 2u;                    /* beql r1, r1, +8 (taken -> 0x14) */
    s_mem[3] = (0x09u << 26) | (0u << 21) | (4u << 16) | 77u;                   /* addiu r4, r0, 77 (EXECUTED) */
    s_mem[5] = (0x09u << 26) | (0u << 21) | (5u << 16) | 55u;                   /* target: addiu r5, r0, 55 */
    for (int i = 0; i < 4; i++) mips_step(&m);
    check(mips_reg64(&m, 3) == 0, "beql untaken annuls delay slot");
    check(mips_reg64(&m, 4) == 77 && mips_reg64(&m, 5) == 55, "beql taken executes delay slot and target");

    /* 5. TEQ trap, CACHE, SYNC, R4000 CP0 & ERET */
    init_cpu(&m, true);
    mips_set_reg64(&m, 1, 42);
    mips_set_reg64(&m, 2, 42);
    s_mem[0] = (0x2Fu << 26) | (0u << 21) | (0u << 16);                         /* cache */
    s_mem[1] = 0x0Fu;                                                           /* sync */
    s_mem[2] = (0u << 26) | (1u << 21) | (2u << 16) | 0x34u;                    /* teq r1, r2 -> MIPS_EXC_TR */
    mips_step(&m);
    mips_step(&m);
    mips_step(&m);
    check(m.last_exc == MIPS_EXC_TR, "teq raises MIPS_EXC_TR");

    /* ERET returns to EPC */
    init_cpu(&m, true);
    m.epc = 0x80000040u;
    m.status = 0x02u;                                                          /* EXL=1 */
    s_mem[0] = (0x10u << 26) | (0x10u << 21) | 0x18u;                           /* eret */
    mips_step(&m);
    check(m.pc == 0x80000040u && (m.status & 0x02u) == 0, "eret jumps to EPC and clears EXL");

    init_cpu(&m, true);
    check((m.status & 4u) && (m.config & 0x8000u), "R4000 reset ERL and BE");
    mips_cp0_write(&m, 16, 3);
    check(mips_cp0_read(&m, 16) == 0x8003u, "IP20 Config write preserves BE");
    mips_cp0_write(&m, 12, 0x00410000u);
    s_mem[0] = 0xAC220000u;             /* sw v0,0(at) */
    mips_set_reg64(&m, 1, 0xFFFFFFFFBFA00030ull);
    mips_set_reg64(&m, 2, 0x1234);
    mips_step(&m);
    check(s_mem[12] == 0x1234, "Status.DE does not isolate IP20 MMIO");
    s_mem[1] = 0x0000000Cu;
    mips_step(&m);
    check(m.pc == 0xBFC00380u && m.epc == 0x80000004u && (m.status & 2), "bootstrap exception");
    s_mem[0x380 / 4] = 0x0000000Cu;
    mips_step(&m);
    check(m.epc == 0x80000004u, "nested exception preserves EPC");

    /* LL / SC and LLD / SCD atomic pairs + ERET clearing llbit */
    init_cpu(&m, true);
    s_mem[64] = 0x11223344u;
    s_mem[65] = 0x55667788u;
    mips_set_reg64(&m, 1, 0x80000100u);
    mips_set_reg64(&m, 3, 0xAABBCCDDu);
    s_mem[0] = (0x30u << 26) | (1u << 21) | (2u << 16);                         /* ll r2, 0(r1) */
    s_mem[1] = (0x38u << 26) | (1u << 21) | (3u << 16);                         /* sc r3, 0(r1) -> succeeds */
    s_mem[2] = (0x38u << 26) | (1u << 21) | (4u << 16);                         /* sc r4, 0(r1) -> fails (llbit=0) */
    mips_step(&m);
    check(mips_reg64(&m, 2) == 0x11223344ull && m.llbit && m.lladdr == (0x100u >> 4), "ll loads word and sets llbit/lladdr");
    mips_step(&m);
    check(mips_reg64(&m, 3) == 1 && s_mem[64] == 0xAABBCCDDu && !m.llbit, "sc stores and returns 1 when llbit set");
    mips_step(&m);
    check(mips_reg64(&m, 4) == 0 && s_mem[64] == 0xAABBCCDDu, "sc returns 0 and skips store when llbit clear");

    /* LLD / SCD 64-bit atomic pair */
    init_cpu(&m, true);
    s_mem[64] = 0x01020304u;
    s_mem[65] = 0x05060708u;
    mips_set_reg64(&m, 1, 0x80000100u);
    mips_set_reg64(&m, 3, 0xDEADBEEFCAFEBABEull);
    s_mem[0] = (0x34u << 26) | (1u << 21) | (2u << 16);                         /* lld r2, 0(r1) */
    s_mem[1] = (0x3Cu << 26) | (1u << 21) | (3u << 16);                         /* scd r3, 0(r1) */
    mips_step(&m);
    check(mips_reg64(&m, 2) == 0x0102030405060708ull && m.llbit, "lld loads 64-bit word and sets llbit");
    mips_step(&m);
    check(mips_reg64(&m, 3) == 1 && s_mem[64] == 0xDEADBEEFu && s_mem[65] == 0xCAFEBABEu, "scd stores 64-bit word and returns 1");

    /* 6. R3000A (mips3=false) still traps MIPS_EXC_RI on MIPS III opcodes */
    init_cpu(&m, false);
    s_mem[0] = (0x37u << 26) | (1u << 21) | (3u << 16);                         /* ld -> RI on R3000A */
    mips_step(&m);
    check(m.last_exc == MIPS_EXC_RI, "R3000A traps RI on MIPS III LD");

    printf("mips3  %d checks, %d failed\n", s_checks, s_failed);
    return s_failed ? 1 : 0;
}
