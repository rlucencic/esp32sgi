/*
 * The MIPS I disassembler (mips.h): LLVM's assembler syntax (its round trip
 * is test/roundtrip.py), registers by their ABI names, branch and jump
 * targets as addresses. Fields an instruction doesn't use are ignored, as
 * the CPU ignores them; what no MIPS I instruction is comes out as .word.
 */
#include <stdio.h>
#include "mips.h"

static const char *const REG[32] = {
    "$zero", "$at", "$v0", "$v1", "$a0", "$a1", "$a2", "$a3",
    "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7",
    "$s0", "$s1", "$s2", "$s3", "$s4", "$s5", "$s6", "$s7",
    "$t8", "$t9", "$k0", "$k1", "$gp", "$sp", "$fp", "$ra",
};

static const char *const COND[16] = {
    "f", "un", "eq", "ueq", "olt", "ult", "ole", "ule",
    "sf", "ngle", "seq", "ngl", "lt", "nge", "le", "ngt",
};

static const char *const MEM[16] = {
    "lb", "lh", "lwl", "lw", "lbu", "lhu", "lwr", NULL,
    "sb", "sh", "swl", "sw", NULL, NULL, "swr", NULL,
};

char *mips_disasm(uint32_t insn, uint32_t pc, char *buf, int len)
{
    const unsigned op = insn >> 26, rs = (insn >> 21) & 31, rt = (insn >> 16) & 31;
    const unsigned rd = (insn >> 11) & 31, sa = (insn >> 6) & 31, fn = insn & 63;
    const int simm = (int16_t)insn;
    const unsigned uimm = insn & 0xFFFF;
    const uint32_t target = pc + 4 + ((uint32_t)simm << 2);
    size_t n = (size_t)len;

    if (insn == 0) {
        snprintf(buf, n, "nop");
        return buf;
    }
    switch (op) {
    case 0x00: {
        static const char *const SHIFT[8] = { "sll", NULL, "srl", "sra", "sllv", NULL, "srlv", "srav" };
        static const char *const ALU[16] = {
            "add", "addu", "sub", "subu", "and", "or", "xor", "nor",
            NULL, NULL, "slt", "sltu", NULL, NULL, NULL, NULL,
        };
        if (fn < 8 && SHIFT[fn]) {
            if (fn < 4) {
                snprintf(buf, n, "%s %s, %s, %u", SHIFT[fn], REG[rd], REG[rt], sa);
            } else {
                snprintf(buf, n, "%s %s, %s, %s", SHIFT[fn], REG[rd], REG[rt], REG[rs]);
            }
            return buf;
        }
        if (fn >= 0x20 && fn < 0x30 && ALU[fn - 0x20]) {
            snprintf(buf, n, "%s %s, %s, %s", ALU[fn - 0x20], REG[rd], REG[rs], REG[rt]);
            return buf;
        }
        switch (fn) {
        case 0x08: snprintf(buf, n, "jr %s", REG[rs]); return buf;
        case 0x09: snprintf(buf, n, "jalr %s, %s", REG[rd], REG[rs]); return buf;
        case 0x0C: {
            unsigned code = (insn >> 6) & 0xFFFFF;
            if (code) {
                snprintf(buf, n, "syscall 0x%x", code);
            } else {
                snprintf(buf, n, "syscall");
            }
            return buf;
        }
        case 0x0D: {
            unsigned c1 = (insn >> 16) & 0x3FF, c2 = (insn >> 6) & 0x3FF;
            if (c2) {
                snprintf(buf, n, "break %u, %u", c1, c2);
            } else if (c1) {
                snprintf(buf, n, "break %u", c1);
            } else {
                snprintf(buf, n, "break");
            }
            return buf;
        }
        case 0x10: snprintf(buf, n, "mfhi %s", REG[rd]); return buf;
        case 0x11: snprintf(buf, n, "mthi %s", REG[rs]); return buf;
        case 0x12: snprintf(buf, n, "mflo %s", REG[rd]); return buf;
        case 0x13: snprintf(buf, n, "mtlo %s", REG[rs]); return buf;
        case 0x18: snprintf(buf, n, "mult %s, %s", REG[rs], REG[rt]); return buf;
        case 0x19: snprintf(buf, n, "multu %s, %s", REG[rs], REG[rt]); return buf;
        case 0x1A: snprintf(buf, n, "div $zero, %s, %s", REG[rs], REG[rt]); return buf;
        case 0x1B: snprintf(buf, n, "divu $zero, %s, %s", REG[rs], REG[rt]); return buf;
        default: break;
        }
        break;
    }
    case 0x01: {
        /* as the CPU decodes them (mips.c): rt bit 0 the condition, 0x10 the link */
        bool link = (rt & 0x1E) == 0x10;
        snprintf(buf, n, "%s %s, 0x%x", (rt & 1) ? (link ? "bgezal" : "bgez") : (link ? "bltzal" : "bltz"),
                 REG[rs], (unsigned)target);
        return buf;
    }
    case 0x02:
    case 0x03:
        snprintf(buf, n, "%s 0x%x", op == 2 ? "j" : "jal",
                 (unsigned)(((pc + 4) & 0xF0000000u) | ((insn & 0x03FFFFFFu) << 2)));
        return buf;
    case 0x04:
    case 0x05:
        snprintf(buf, n, "%s %s, %s, 0x%x", op == 4 ? "beq" : "bne", REG[rs], REG[rt], (unsigned)target);
        return buf;
    case 0x06:
    case 0x07:
        snprintf(buf, n, "%s %s, 0x%x", op == 6 ? "blez" : "bgtz", REG[rs], (unsigned)target);
        return buf;
    case 0x08: case 0x09: case 0x0A: case 0x0B: {
        static const char *const NAME[4] = { "addi", "addiu", "slti", "sltiu" };
        snprintf(buf, n, "%s %s, %s, %d", NAME[op - 8], REG[rt], REG[rs], simm);
        return buf;
    }
    case 0x0C: case 0x0D: case 0x0E: {
        static const char *const NAME[3] = { "andi", "ori", "xori" };
        snprintf(buf, n, "%s %s, %s, 0x%x", NAME[op - 0x0C], REG[rt], REG[rs], uimm);
        return buf;
    }
    case 0x0F:
        snprintf(buf, n, "lui %s, 0x%x", REG[rt], uimm);
        return buf;
    case 0x10: case 0x11: case 0x12: case 0x13: {
        unsigned z = op & 3;
        if (rs == 0x08) {
            snprintf(buf, n, "bc%u%c 0x%x", z, (rt & 1) ? 't' : 'f', (unsigned)target);
            return buf;
        }
        if (z == 1 && (rs == 0x00 || rs == 0x04)) {
            snprintf(buf, n, "%s %s, $f%u", rs ? "mtc1" : "mfc1", REG[rt], rd);
            return buf;
        }
        if (rs == 0x00 || rs == 0x02 || rs == 0x04 || rs == 0x06) {
            static const char *const MOVE[4] = { "mf", "cf", "mt", "ct" };
            snprintf(buf, n, "%sc%u %s, $%u", MOVE[rs >> 1], z, REG[rt], rd);
            return buf;
        }
        if (z == 0 && (rs & 0x10)) {
            const char *name = fn == 0x01 ? "tlbr" : fn == 0x02 ? "tlbwi" : fn == 0x06 ? "tlbwr" :
                               fn == 0x08 ? "tlbp" : fn == 0x10 ? "rfe" : NULL;
            if (name && (insn & 0x01FFFFC0u) == 0) {
                snprintf(buf, n, "%s", name);
                return buf;
            }
        }
        if (z == 1 && (rs == 0x10 || rs == 0x11 || rs == 0x14)) {
            const char fmt = rs == 0x10 ? 's' : rs == 0x11 ? 'd' : 'w';
            const unsigned fs = rd, ft = rt, fd = sa;
            static const char *const ARITH[8] = { "add", "sub", "mul", "div", NULL, "abs", "mov", "neg" };
            if (fmt != 'w' && fn < 8 && ARITH[fn]) {
                if (fn < 4) {
                    snprintf(buf, n, "%s.%c $f%u, $f%u, $f%u", ARITH[fn], fmt, fd, fs, ft);
                } else {
                    snprintf(buf, n, "%s.%c $f%u, $f%u", ARITH[fn], fmt, fd, fs);
                }
                return buf;
            }
            if ((fn == 0x20 && fmt != 's') || (fn == 0x21 && fmt != 'd') || (fn == 0x24 && fmt != 'w')) {
                snprintf(buf, n, "cvt.%c.%c $f%u, $f%u", fn == 0x20 ? 's' : fn == 0x21 ? 'd' : 'w', fmt, fd, fs);
                return buf;
            }
            if (fmt != 'w' && fn >= 0x30) {
                snprintf(buf, n, "c.%s.%c $f%u, $f%u", COND[fn & 15], fmt, fs, ft);
                return buf;
            }
        }
        if (rs & 0x10) {
            snprintf(buf, n, "cop%u 0x%x", z, (unsigned)(insn & 0x01FFFFFFu));
            return buf;
        }
        break;
    }
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26:
    case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2E:
        snprintf(buf, n, "%s %s, %d(%s)", MEM[op - 0x20], REG[rt], simm, REG[rs]);
        return buf;
    case 0x30: case 0x31: case 0x32: case 0x33:
    case 0x38: case 0x39: case 0x3A: case 0x3B: {
        unsigned z = op & 3;
        const char *kind = op < 0x38 ? "lwc" : "swc";
        if (z == 1) {
            snprintf(buf, n, "%s1 $f%u, %d(%s)", kind, rt, simm, REG[rs]);
        } else {
            snprintf(buf, n, "%s%u $%u, %d(%s)", kind, z, rt, simm, REG[rs]);
        }
        return buf;
    }
    default:
        break;
    }
    snprintf(buf, n, ".word 0x%08x", (unsigned)insn);
    return buf;
}
