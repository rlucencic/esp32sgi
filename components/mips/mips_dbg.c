/*
 * The MIPS CPU (R3000A) for the debugger (emudbg.h): registers (PC, nPC,
 * Status, Cause, EPC, HI, LO, $zero-$ra, clocks), the disassembler, calls,
 * returns (accounting for the branch delay slot), and the exception
 * vectors. Memory is the machine's: it gives peek and poke in its
 * emudbg_cpu_t.
 */
#include <stddef.h>
#include "mips.h"
#include "mips_dbg.h"

#if EMUDBG_ENABLED

static const emudbg_reg_t s_regs[] = {
    { "PC", 32, EMUDBG_REG_PC, NULL },
    { "nPC", 32, 0, NULL },
    /* CP0 Status (R3000): CU3..0(31:28) -(27:23) BEV(22) TS(21) PE(20) CM(19) PZ(18) SwC(17) IsC(16) IM7..0(15:8) -(7:6) KUo(5) IEo(4) KUp(3) IEp(2) KUc(1) IEc(0) */
    { "SR", 32, EMUDBG_REG_FLAGS, "3210-----BTPCZSI--------oOpPcC" },
    { "Cause", 32, EMUDBG_REG_RO, NULL },
    { "EPC", 32, 0, NULL },
    { "HI", 32, 0, NULL },
    { "LO", 32, 0, NULL },
    { "zero", 32, EMUDBG_REG_RO, NULL }, { "at", 32, 0, NULL }, { "v0", 32, 0, NULL }, { "v1", 32, 0, NULL },
    { "a0", 32, 0, NULL }, { "a1", 32, 0, NULL }, { "a2", 32, 0, NULL }, { "a3", 32, 0, NULL },
    { "t0", 32, 0, NULL }, { "t1", 32, 0, NULL }, { "t2", 32, 0, NULL }, { "t3", 32, 0, NULL },
    { "t4", 32, 0, NULL }, { "t5", 32, 0, NULL }, { "t6", 32, 0, NULL }, { "t7", 32, 0, NULL },
    { "s0", 32, 0, NULL }, { "s1", 32, 0, NULL }, { "s2", 32, 0, NULL }, { "s3", 32, 0, NULL },
    { "s4", 32, 0, NULL }, { "s5", 32, 0, NULL }, { "s6", 32, 0, NULL }, { "s7", 32, 0, NULL },
    { "t8", 32, 0, NULL }, { "t9", 32, 0, NULL }, { "k0", 32, 0, NULL }, { "k1", 32, 0, NULL },
    { "gp", 32, 0, NULL },
    { "sp", 32, EMUDBG_REG_SP, NULL },
    { "fp", 32, 0, NULL },
    { "ra", 32, 0, NULL },
    { "clocks", 32, EMUDBG_REG_RO, NULL },
};

enum { R_PC, R_NPC, R_SR, R_CAUSE, R_EPC, R_HI, R_LO, R_ZERO, R_CLOCKS = R_ZERO + 32 };

static uint32_t get_reg(emudbg_cpu_t *cpu, int reg)
{
    const mips_t *m = cpu->core;
    switch (reg) {
    case R_PC: return m->pc;
    case R_NPC: return m->npc;
    case R_SR: return m->status;
    case R_CAUSE: return m->cause;
    case R_EPC: return m->epc;
    case R_HI: return m->hi;
    case R_LO: return m->lo;
    case R_CLOCKS: return (uint32_t)m->clk;
    default: return m->r[reg - R_ZERO];
    }
}

static void set_reg(emudbg_cpu_t *cpu, int reg, uint32_t v)
{
    mips_t *m = cpu->core;
    switch (reg) {
    case R_PC:
        m->pc = v & ~3u;
        m->npc = m->pc + 4u;
        m->delay = false;
        break;
    case R_NPC:
        m->npc = v & ~3u;
        break;
    case R_SR:
        m->status = v;
        break;
    case R_CAUSE:
    case R_CLOCKS:
        break;
    case R_EPC:
        m->epc = v;
        break;
    case R_HI:
        m->hi = v;
        break;
    case R_LO:
        m->lo = v;
        break;
    default:
        if (reg > R_ZERO) {
            m->r[reg - R_ZERO] = v;
        }
        break;
    }
}

static uint8_t peek(emudbg_cpu_t *cpu, uint32_t addr)
{
    (void)cpu;
    (void)addr;
    return 0xFF;
}

static void poke(emudbg_cpu_t *cpu, uint32_t addr, uint8_t v)
{
    (void)cpu;
    (void)addr;
    (void)v;
}

static uint8_t peek_cpu(emudbg_cpu_t *cpu, uint32_t addr)
{
    return cpu->peek ? cpu->peek(cpu->ctx, addr) : 0xFF;
}

static uint32_t peek32(emudbg_cpu_t *cpu, uint32_t addr)
{
    addr &= ~3u;
    return (uint32_t)peek_cpu(cpu, addr) << 24 | (uint32_t)peek_cpu(cpu, addr + 1u) << 16 |
           (uint32_t)peek_cpu(cpu, addr + 2u) << 8 | peek_cpu(cpu, addr + 3u);
}

static int disassemble(emudbg_cpu_t *cpu, uint32_t addr, char *buf, int len)
{
    mips_disasm(peek32(cpu, addr), addr & ~3u, buf, len);
    return 4;
}

static bool is_jr_ra(uint32_t op)
{
    /* SPECIAL (0) JR (func 8) with rs == $ra (31) */
    return (op >> 26) == 0 && (op & 63u) == 8 && ((op >> 21) & 31u) == 31;
}

static emudbg_insn_t insn(emudbg_cpu_t *cpu, uint32_t addr)
{
    const mips_t *m = cpu->core;
    uint32_t op = peek32(cpu, addr);
    /* RFE is usually placed in the delay slot of JR $k0; JR $ra has a delay
     * slot too: mark the delay slot as the return so next/out stop at the
     * return target after the delay slot has run.
     */
    if (op == 0x42000010u) {                                    /* RFE */
        return EMUDBG_INSN_RETURN;
    }
    if (m->pc == addr && m->delay && is_jr_ra(peek32(cpu, addr - 4u))) {
        return EMUDBG_INSN_RETURN;
    }
    unsigned hi = op >> 26;
    if (hi == 3) {
        return EMUDBG_INSN_CALL;                                /* JAL */
    }
    if (hi == 0) {
        unsigned fn = op & 63u;
        if (fn == 9 || fn == 12) {                              /* JALR, SYSCALL */
            return EMUDBG_INSN_CALL;
        }
    } else if (hi == 1) {
        unsigned rt = (op >> 16) & 31u;
        if (rt == 0x10 || rt == 0x11) {                         /* BLTZAL, BGEZAL */
            return EMUDBG_INSN_CALL;
        }
    }
    return EMUDBG_INSN_OTHER;
}

static int interrupts(emudbg_cpu_t *cpu, uint32_t *entries, int max)
{
    const mips_t *m = cpu->core;
    bool bev = (m->status & (1u << 22)) != 0;
    int n = 0;
    if (n < max) {
        entries[n++] = bev ? 0xBFC00180u : 0x80000080u;         /* general exception */
    }
    if (n < max) {
        entries[n++] = bev ? 0xBFC00100u : 0x80000000u;         /* UTLB miss */
    }
    return n;
}

static void dbg_hook(mips_t *m)
{
    const uint8_t *map = m->dbg_map;
    if (map && emudbg_map24(map, m->pc)) {
        emudbg_hit(m->dbg, m->pc);
    }
}

static void set_map(emudbg_cpu_t *cpu, const uint8_t *map)
{
    mips_t *m = cpu->core;
    m->dbg = cpu;
    m->dbg_map = map;
    m->hook = map ? dbg_hook : NULL;
}

const emudbg_arch_t emudbg_arch_mips = {
    .arch = "mips",
    .addr_bits = 32,
    .regs = s_regs,
    .reg_count = (int)(sizeof(s_regs) / sizeof(s_regs[0])),
    .get_reg = get_reg,
    .set_reg = set_reg,
    .peek = peek,
    .poke = poke,
    .disassemble = disassemble,
    .insn = insn,
    .interrupts = interrupts,
    .stack = NULL,
    .set_map = set_map,
};

#endif
