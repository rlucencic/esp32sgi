#pragma once

/* What mips.c shares with mips_fpu.c */
#include "mips.h"

/* Takes an exception: the load in flight completes, EPC/BD from the
 * instruction under way, the KU/IE stack pushed, PC to the vector (the UTLB
 * miss vector or the general one)
 */
void mips_exception(mips_t *m, int code, bool utlb);

/* The interrupt inputs as Cause.IP shows them (bits 15:10), the FPU's
 * output included
 */
static inline uint32_t mips_ip_lines(const mips_t *m)
{
    uint32_t lines = m->irq | (uint32_t)m->fpu_line << (m->model.fpu_irq & 7);
    return (lines & 0x3F) << 10;
}

/* The wait-loop skip's check (mips_wait.c): if the CPU spins in a wait loop
 * clk goes to until (1); -1: ask again after the next instruction (a delay
 * slot, a load in flight); 0 no */
int mips_wait_check(mips_t *m);

/* The check would find pc's stretch quiet now (no loop to pass there, found
 * not long ago: MIPS_WAIT_NO_QUIET) */
bool mips_wait_quiet(const mips_t *m, uint32_t pc);

/* va's physical address as mips_peek_insn() and mips_peek_load() find it
 * (no exception, no state the CPU shows); false where the access would
 * fault. *cached: through the caches */
bool mips_peek_translate(const mips_t *m, uint32_t va, uint32_t *pa, bool *cached);

/* The R3010 (mips_fpu.c): COP1's moves and operations with CU1 set and an
 * FPU fitted (BC1 and LWC1/SWC1 are mips.c's)
 */
void mips_fpu_cop1(mips_t *m, uint32_t insn);
/* Its interrupt output from FCR31 (an enabled cause or UnImp) */
void mips_fpu_update_line(mips_t *m);
