"""The MIPS core's control flow, delay slots, exceptions, CP0, TLB, caches
and FPU, against the manuals.

    programs.py --lib build/libmipsshim.so [--llvm /usr/lib/llvm-18/bin]

What the random comparison (diff.py) can't reach, each case's expected
result worked out from the IDT R30xx Family Software Reference Manual
([R30xx]) and the IDT79R3051 Hardware User's Manual ([R3051]):
  - every branch and jump, each condition taken and not, the delay slot
    run either way, the links (BLTZAL/BGEZAL's whether taken or not),
    BC0/BC1 on the CpCond inputs
  - the load delay: the old value in the slot, the slot's own write
    winning, back-to-back loads, LWL/LWR merging with a load in flight,
    MFC0/MFC1/CFC1's delay, a load completing when its slot faults or is
    interrupted
  - ADD/ADDI/SUB overflow, MULT/MULTU/DIV/DIVU with signs and divide by
    zero, the HI/LO interlock's clocks
  - LWL/LWR/SWL/SWR at every offset
  - every exception: ExcCode, EPC, BD, BadVAddr, Context, EntryHi, the
    KU/IE stack, the vectors (UTLB/general, BEV), RFE, user mode
  - the TLB: TLBR/TLBWI/TLBWR/TLBP, Random's range and count, refill
    through a real UTLB handler, invalid, Mod, G and ASIDs, N, shutdown
  - the caches: [R30xx] ch. 5's own size_cache and flush_cache routines,
    CM, isolation and swapping, write-through, partial stores, stale data
    after an uncached write, block refill, fetches from the I-cache
  - the R3010: arithmetic, compares and BC1, FCR0/FCR31, rounding modes,
    the unimplemented trap and its interrupt, LWC1/SWC1
"""
import argparse
import ctypes
import os
import re
import struct
from fractions import Fraction
import subprocess
import sys
import tempfile

p = argparse.ArgumentParser()
p.add_argument("--lib", required=True)
p.add_argument("--llvm", default="/usr/lib/llvm-18/bin")
a = p.parse_args()

lib = ctypes.CDLL(a.lib)
V, U32, U64, I = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int
for name, res, args in (
        ("shim_new", V, [I, I, I, I, I]),
        ("shim_free", None, [V]),
        ("shim_set_reg", None, [V, I, U32]),
        ("shim_get_reg", U32, [V, I]),
        ("shim_set_hilo", None, [V, U32, U32]),
        ("shim_get_hi", U32, [V]),
        ("shim_get_lo", U32, [V]),
        ("shim_set_pc", None, [V, U32]),
        ("shim_get_pc", U32, [V]),
        ("shim_get_npc", U32, [V]),
        ("shim_get_delay", I, [V]),
        ("shim_cp0", U32, [V, I]),
        ("shim_set_cp0", None, [V, I, U32]),
        ("shim_set_status_raw", None, [V, U32]),
        ("shim_set_tlb", None, [V, I, U32, U32]),
        ("shim_tlb_hi", U32, [V, I]),
        ("shim_tlb_lo", U32, [V, I]),
        ("shim_set_irq", None, [V, I]),
        ("shim_set_cpcond", None, [V, I, I]),
        ("shim_clk", U64, [V]),
        ("shim_set_clk", None, [V, U64]),
        ("shim_set_wait", None, [V, U32]),
        ("shim_insns", U64, [V]),
        ("shim_fetches", U64, [V]),
        ("shim_reads", U64, [V]),
        ("shim_writes", U64, [V]),
        ("shim_bad_writes", U64, [V]),
        ("shim_last_write_pa", U32, [V]),
        ("shim_last_write_value", U32, [V]),
        ("shim_last_write_size", I, [V]),
        ("shim_ram", ctypes.POINTER(ctypes.c_uint8), [V]),
        ("shim_mem_write", None, [V, U32, ctypes.c_char_p, U32]),
        ("shim_mem_read", None, [V, U32, ctypes.c_void_p, U32]),
        ("shim_rom", ctypes.POINTER(ctypes.c_uint8), [V]),
        ("shim_reset", None, [V]),
        ("shim_fpr", U32, [V, I]),
        ("shim_set_fpr", None, [V, I, U32]),
        ("shim_fcr31", U32, [V]),
        ("shim_set_fcr31", None, [V, U32]),
        ("shim_fpu_line", I, [V]),
        ("shim_ld_reg", I, [V]),
        ("shim_ld_val", U32, [V]),
        ("shim_cache_tag", U32, [V, I, U32]),
        ("shim_cache_data", U32, [V, I, U32]),
        ("shim_step", I, [V]),
        ("shim_run", U64, [V, U64]),
        ("shim_set_wait_skip", None, [V, I]),
        ("shim_wait_skips", U64, [V]),
        ("shim_disasm", ctypes.c_char_p, [U32, U32])):
    f = getattr(lib, name)
    f.restype = res
    f.argtypes = args

KSEG0, KSEG1 = 0x80000000, 0xA0000000
CODE = 0x2000                     # physical: the programs
DATA = 0x10000                    # physical: their data
ROM = 0x1FC00000

# ExcCodes
INT, MOD, TLBL, TLBS, ADEL, ADES, IBE, DBE, SYS, BP, RI, CPU, OV = range(13)
# Status
IEC, KUC, IEP, KUP, IEO, KUO = 1, 2, 4, 8, 16, 32
ISC, SWC, CM, TS, BEV, CU0, CU1 = 0x10000, 0x20000, 0x80000, 0x200000, 0x400000, 0x10000000, 0x20000000

fails = 0
checks = 0


def check(what, got, want):
    global fails, checks
    checks += 1
    if got != want:
        fails += 1
        if fails <= 40:
            print("FAIL %s: %s, want %s" % (what, hex(got) if isinstance(got, int) else got,
                                            hex(want) if isinstance(want, int) else want))


def assemble(src):
    """Raw bytes of MIPS I assembly (LLVM's assembler; no reordering, no macros)"""
    with tempfile.TemporaryDirectory() as d:
        s, o, b = (os.path.join(d, n) for n in ("t.s", "t.o", "t.bin"))
        with open(s, "w") as f:
            # (LLVM 18 has no rfe)
            src = re.sub(r"(?m)^(\s*(?:\w+:)?\s*)rfe\s*$", r"\1.word 0x42000010", src)
            f.write(".set noreorder\n.set noat\n.set nomacro\n" + src + "\n")
        r = subprocess.run([os.path.join(a.llvm, "llvm-mc"), "-triple=mips", "-mcpu=mips1", "-filetype=obj",
                            s, "-o", o], capture_output=True, text=True)
        if r.returncode:
            sys.exit("assembler: %s\n%s" % (r.stderr, src))
        subprocess.run([os.path.join(a.llvm, "llvm-objcopy"), "-O", "binary", "-j", ".text", o, b], check=True)
        return open(b, "rb").read()


class M:
    """A CPU with the shim's memory; no caches unless asked, Status 0 (BEV off)"""

    def __init__(self, icache=0, dcache=0, iblock=1, dblock=1, fpu=False, status=0):
        self.t = lib.shim_new(icache, dcache, iblock, dblock, 1 if fpu else 0)
        lib.shim_set_status_raw(self.t, status)

    def __del__(self):
        lib.shim_free(self.t)

    def load(self, code, pa):
        if pa >= ROM:
            mem = lib.shim_rom(self.t)
            for k, byte in enumerate(code):
                mem[pa - ROM + k] = byte
        else:
            lib.shim_mem_write(self.t, pa, bytes(code), len(code))   # (the RAM's host-order words)

    def mem(self, pa, n):
        buf = ctypes.create_string_buffer(n)
        lib.shim_mem_read(self.t, pa, buf, n)
        return buf.raw

    def word(self, pa):
        return int.from_bytes(self.mem(pa, 4), "big")

    def set_word(self, pa, v):
        self.load(struct.pack(">I", v & 0xFFFFFFFF), pa)

    def byte(self, pa):
        return self.mem(pa, 1)[0]

    def start(self, src, at=CODE, seg=KSEG1, **regs):
        self.load(assemble(src), at)
        for k, v in regs.items():
            self.r(REGS.index(k), v)
        lib.shim_set_pc(self.t, seg | at)
        return self

    def r(self, n, v=None):
        if isinstance(n, str):
            n = REGS.index(n)
        if v is None:
            return lib.shim_get_reg(self.t, n)
        lib.shim_set_reg(self.t, n, v & 0xFFFFFFFF)

    def step(self, n=1):
        """n instructions; the exceptions taken (ExcCode or -1 each)"""
        return [lib.shim_step(self.t) for _ in range(n)]

    def step1(self):
        return lib.shim_step(self.t)

    def until_pc(self, pc, limit=100000):
        for _ in range(limit):
            if self.pc == pc:
                return True
            lib.shim_step(self.t)
        return False

    def cp0(self, n, v=None):
        if v is None:
            return lib.shim_cp0(self.t, n)
        lib.shim_set_cp0(self.t, n, v)

    @property
    def pc(self):
        return lib.shim_get_pc(self.t)

    @property
    def status(self):
        return lib.shim_cp0(self.t, 12)

    @property
    def cause(self):
        return lib.shim_cp0(self.t, 13)

    @property
    def epc(self):
        return lib.shim_cp0(self.t, 14)

    @property
    def badvaddr(self):
        return lib.shim_cp0(self.t, 8)

    @property
    def clk(self):
        return lib.shim_clk(self.t)


REGS = ["zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"]


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def u32(v):
    return v & 0xFFFFFFFF


# ---- Branches: every condition, taken or not, the delay slot always ----
BRANCHES = [
    # (name, source with a's register a0 and b's a1, taken(a, b), links)
    ("beq", "beq $a0, $a1, 1f", lambda x, y: x == y, False),
    ("bne", "bne $a0, $a1, 1f", lambda x, y: x != y, False),
    ("blez", "blez $a0, 1f", lambda x, y: s32(x) <= 0, False),
    ("bgtz", "bgtz $a0, 1f", lambda x, y: s32(x) > 0, False),
    ("bltz", "bltz $a0, 1f", lambda x, y: s32(x) < 0, False),
    ("bgez", "bgez $a0, 1f", lambda x, y: s32(x) >= 0, False),
    ("bltzal", "bltzal $a0, 1f", lambda x, y: s32(x) < 0, True),
    ("bgezal", "bgezal $a0, 1f", lambda x, y: s32(x) >= 0, True),
]
VALUES = [0, 1, 5, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFFB]
for name, src, taken, links in BRANCHES:
    code = src + "\n addiu $t0, $t0, 1\n addiu $t1, $t1, 1\n nop\n1: addiu $t2, $t2, 1\n"
    for x in VALUES:
        for y in (VALUES if name in ("beq", "bne") else [0]):
            m = M().start(code, a0=x, a1=y)
            m.step()
            tk = taken(x, y)
            what = "%s %x,%x" % (name, x, y)
            check(what + ": pc the slot", m.pc, KSEG1 | CODE + 4)
            check(what + ": delay flag", lib.shim_get_delay(m.t), 1)
            check(what + ": npc", lib.shim_get_npc(m.t), KSEG1 | (CODE + 16 if tk else CODE + 8))
            if links:
                check(what + ": ra (linked taken or not)", m.r("ra"), KSEG1 | CODE + 8)
            else:
                check(what + ": ra untouched", m.r("ra"), 0)
            m.step()
            check(what + ": slot ran", m.r("t0"), 1)
            m.step()
            check(what + ": then", (m.r("t1"), m.r("t2")), (0, 1) if tk else (1, 0))

# a backward branch: the target from the delay slot's address
m = M().start("nop\nnop\n2: nop\n beq $zero, $zero, 2b\n nop\n")
m.step(4)
check("backward beq: npc", lib.shim_get_npc(m.t), KSEG1 | CODE + 8)
# REGIMM's other rt values: BLTZ/BGEZ (no RI, [R3051] §5), the link only for 0x10/0x11
for rt, cond_ge, link in ((0x02, False, False), (0x03, True, False), (0x12, False, False), (0x13, True, False),
                          (0x10, False, True), (0x11, True, True), (0x18, False, False)):
    m = M()
    m.load(struct.pack(">I", 0x04000000 | (4 << 21) | (rt << 16) | 3), CODE)
    lib.shim_set_pc(m.t, KSEG1 | CODE)
    m.r("a0", 0xFFFFFFFF)
    exc = m.step1()
    check("regimm rt %02x: no exception" % rt, exc, -1)
    check("regimm rt %02x: taken" % rt, lib.shim_get_npc(m.t), KSEG1 | (CODE + 8 if cond_ge else CODE + 16))
    check("regimm rt %02x: link" % rt, m.r("ra"), (KSEG1 | CODE + 8) if link else 0)

# J, JAL, JR, JALR
m = M().start("j 0x2010\n addiu $t0, $zero, 1\n")
m.step()
check("j: npc (pc's top 4 bits)", lib.shim_get_npc(m.t), KSEG1 | 0x2010)
m.step()
check("j: slot ran", m.r("t0"), 1)
check("j: pc the target", m.pc, KSEG1 | 0x2010)
m = M().start("jal 0x2010\n nop\n")
m.step()
check("jal: ra", m.r("ra"), KSEG1 | CODE + 8)
m = M().start("jr $a0\n addiu $t0, $zero, 1\n", a0=KSEG1 | 0x3000)
m.step(2)
check("jr: pc", m.pc, KSEG1 | 0x3000)
check("jr: slot", m.r("t0"), 1)
m = M().start("jalr $t5, $a0\n nop\n", a0=KSEG1 | 0x3000)
m.step()
check("jalr: link in rd", m.r("t5"), KSEG1 | CODE + 8)
check("jalr: npc", lib.shim_get_npc(m.t), KSEG1 | 0x3000)
m = M().start("jalr $a0, $a0\n nop\n", a0=KSEG1 | 0x3000)
m.step()
check("jalr rd == rs: the old rs is the target", lib.shim_get_npc(m.t), KSEG1 | 0x3000)
check("jalr rd == rs: rd the link", m.r("a0"), KSEG1 | CODE + 8)
# a jump in a jump's delay slot: one instruction at the first target, then the second's
m = M().start("j 0x2100\n j 0x2200\n", at=CODE)
m.step(2)
check("jump in a delay slot: pc the first target", m.pc, KSEG1 | 0x2100)
check("jump in a delay slot: npc the second", lib.shim_get_npc(m.t), KSEG1 | 0x2200)

# BC0F/BC0T on CpCond0, BC2/BC3 on theirs (CU2/CU3 set)
for cop in (0, 2, 3):
    for level in (0, 1):
        for t_ in (0, 1):
            word = (0x10 + cop) << 26 | 0x08 << 21 | t_ << 16 | 3
            m = M(status=CU0 << cop if cop else 0)
            m.load(struct.pack(">I", word), CODE)
            lib.shim_set_pc(m.t, KSEG1 | CODE)
            lib.shim_set_cpcond(m.t, cop, level)
            check("bc%d%s cpcond %d" % (cop, "t" if t_ else "f", level), m.step1(), -1)
            check("bc%d%s cpcond %d: taken" % (cop, "t" if t_ else "f", level), lib.shim_get_npc(m.t),
                  KSEG1 | (CODE + 16 if level == t_ else CODE + 8))

# ---- The load delay ----
m = M().start("lw $t0, 0($a0)\n addu $t1, $t0, $zero\n addu $t2, $t0, $zero\n", a0=KSEG1 | DATA, t0=0x1111)
m.set_word(DATA, 0xCAFEF00D)
m.step(3)
check("load delay: the slot sees the old value", m.r("t1"), 0x1111)
check("load delay: the next sees the new", m.r("t2"), 0xCAFEF00D)
m = M().start("lw $t0, 0($a0)\n addiu $t0, $zero, 5\n addu $t1, $t0, $zero\n", a0=KSEG1 | DATA)
m.set_word(DATA, 0xCAFEF00D)
m.step(3)
check("load delay: the slot's own write wins", (m.r("t0"), m.r("t1")), (5, 5))
m = M().start("lw $t0, 0($a0)\n lw $t0, 4($a0)\n addu $t1, $t0, $zero\n addu $t2, $t0, $zero\n",
              a0=KSEG1 | DATA, t0=7)
m.set_word(DATA, 0xAAAA0001)
m.set_word(DATA + 4, 0xBBBB0002)
m.step(4)
check("back-to-back loads: the first in the second's slot", m.r("t1"), 0xAAAA0001)
check("back-to-back loads: then the second", m.r("t2"), 0xBBBB0002)
m = M().start("lb $t0, 1($a0)\n lbu $t1, 1($a0)\n lh $t2, 2($a0)\n lhu $t3, 2($a0)\n nop\n", a0=KSEG1 | DATA)
m.set_word(DATA, 0x0180FF7F)
m.step(5)
check("lb sign-extends", m.r("t0"), 0xFFFFFF80)
check("lbu", m.r("t1"), 0x80)
check("lh sign-extends", m.r("t2"), 0xFFFFFF7F)
check("lhu", m.r("t3"), 0xFF7F)
# LWL/LWR in each other's delay slot: the unaligned word
for off in range(4):
    m = M().start("lwl $t0, 0($a0)\n lwr $t0, 3($a0)\n nop\n addu $t1, $t0, $zero\n", a0=KSEG1 | DATA + off,
                  t0=0x55555555)
    m.load(bytes(range(0x10, 0x20)), DATA)
    m.step(4)
    want = int.from_bytes(bytes(range(0x10 + off, 0x14 + off)), "big")
    check("lwl/lwr pair at +%d" % off, m.r("t1"), want)
# LWR merging with a plain load in flight
m = M().start("lw $t0, 0($a0)\n lwr $t0, 1($a1)\n nop\n nop\n", a0=KSEG1 | DATA, a1=KSEG1 | DATA + 8, t0=0x99999999)
m.set_word(DATA, 0x11223344)
m.set_word(DATA + 8, 0xAABBCCDD)
m.step(4)
check("lwr merges with the lw in flight", m.r("t0"), 0x1122AABB)
# MFC0's delay
m = M(status=0x0000FF00).start("mfc0 $t0, $12\n addu $t1, $t0, $zero\n addu $t2, $t0, $zero\n", t0=3)
m.step(3)
check("mfc0 delay: the slot sees the old value", m.r("t1"), 3)
check("mfc0 delay: then SR", m.r("t2"), 0x0000FF00)
# a load whose slot takes an exception still completes
m = M().start("lw $t0, 0($a0)\n syscall\n", a0=KSEG1 | DATA, t0=1)
m.set_word(DATA, 0x12345678)
excs = m.step(2)
check("load then syscall: Sys", excs[1], SYS)
check("load then syscall: the load completed", m.r("t0"), 0x12345678)
check("load then syscall: EPC at the syscall", m.epc, KSEG1 | CODE + 4)
# ... or is interrupted
m = M(status=0x0400 | IEC).start("lw $t0, 0($a0)\n addu $t1, $t0, $zero\n", a0=KSEG1 | DATA, t0=1)
m.set_word(DATA, 0x12345678)
m.step()
lib.shim_set_irq(m.t, 1)
check("load then interrupt: Int", m.step1(), INT)
check("load then interrupt: the load completed", m.r("t0"), 0x12345678)
check("load then interrupt: EPC the slot", m.epc, KSEG1 | CODE + 4)
check("load then interrupt: the slot not run", m.r("t1"), 0)
# a load that faults doesn't write
m = M().start("lw $t0, 1($a0)\n", a0=KSEG1 | DATA, t0=0x77)
check("lw misaligned: AdEL", m.step1(), ADEL)
check("lw misaligned: t0 kept", m.r("t0"), 0x77)
check("lw misaligned: nothing in flight", lib.shim_ld_reg(m.t), 0)
# r0 stays 0
m = M().start("addiu $zero, $zero, 5\n lw $zero, 0($a0)\n nop\n nop\n", a0=KSEG1 | DATA)
m.set_word(DATA, 0x12345678)
m.step(4)
check("r0 stays 0", m.r(0), 0)

# ---- Overflow ----
for src, regs, ov, res in (
        ("add $t0, $a0, $a1", dict(a0=0x7FFFFFFF, a1=1), True, 0),
        ("add $t0, $a0, $a1", dict(a0=0x80000000, a1=0xFFFFFFFF), True, 0),
        ("add $t0, $a0, $a1", dict(a0=0x7FFFFFFF, a1=0xFFFFFFFF), False, 0x7FFFFFFE),
        ("add $t0, $a0, $a1", dict(a0=0xFFFFFFFF, a1=0xFFFFFFFF), False, 0xFFFFFFFE),
        ("addi $t0, $a0, 1", dict(a0=0x7FFFFFFF), True, 0),
        ("addi $t0, $a0, -1", dict(a0=0x80000000), True, 0),
        ("addi $t0, $a0, -32768", dict(a0=0x80008000), False, 0x80000000),
        ("addi $t0, $a0, -32768", dict(a0=0x80007FFF), True, 0),
        ("sub $t0, $a0, $a1", dict(a0=0x80000000, a1=1), True, 0),
        ("sub $t0, $a0, $a1", dict(a0=0x7FFFFFFF, a1=0xFFFFFFFF), True, 0),
        ("sub $t0, $a0, $a1", dict(a0=0, a1=0x80000000), True, 0),
        ("sub $t0, $a0, $a1", dict(a0=0xFFFFFFFF, a1=0x7FFFFFFF), False, 0x80000000),
        ("addu $t0, $a0, $a1", dict(a0=0x7FFFFFFF, a1=1), False, 0x80000000),
        ("subu $t0, $a0, $a1", dict(a0=0x80000000, a1=1), False, 0x7FFFFFFF),
        ("addiu $t0, $a0, 1", dict(a0=0x7FFFFFFF), False, 0x80000000)):
    m = M().start(src + "\n", t0=0xDEAD, **regs)
    exc = m.step1()
    if ov:
        check(src + " %s: Ov" % regs, exc, OV)
        check(src + " %s: rd unchanged" % regs, m.r("t0"), 0xDEAD)
        check(src + " %s: EPC" % regs, m.epc, KSEG1 | CODE)
    else:
        check(src + " %s: no trap" % regs, exc, -1)
        check(src + " %s: result" % regs, m.r("t0"), u32(res))

# ---- MULT/DIV ----
def muldiv(src, x, y):
    m = M().start(src + "\n mfhi $t0\n mflo $t1\n", a0=x, a1=y)
    excs = m.step(3)
    return excs, m.r("t0"), m.r("t1")


for x, y in ((7, 3), (u32(-7), 3), (7, u32(-3)), (u32(-7), u32(-3)), (0x80000000, 0x80000000),
             (0x7FFFFFFF, 0x7FFFFFFF), (0xFFFFFFFF, 0xFFFFFFFF), (0x12345678, 0x9ABCDEF0), (0, 0xFFFFFFFF)):
    p_ = (s32(x) * s32(y)) & 0xFFFFFFFFFFFFFFFF
    excs, hi, lo = muldiv("mult $a0, $a1", x, y)
    check("mult %x*%x" % (x, y), (hi, lo), (p_ >> 32, p_ & 0xFFFFFFFF))
    p_ = x * y
    excs, hi, lo = muldiv("multu $a0, $a1", x, y)
    check("multu %x*%x" % (x, y), (hi, lo), (p_ >> 32, p_ & 0xFFFFFFFF))
for x, y in ((7, 2), (u32(-7), 2), (7, u32(-2)), (u32(-7), u32(-2)), (100, 7), (0xFFFFFFFF, 1),
             (0x80000000, 2), (5, 0x7FFFFFFF)):
    q = abs(s32(x)) // abs(s32(y))
    if (s32(x) < 0) != (s32(y) < 0):
        q = -q
    r_ = s32(x) - q * s32(y)
    excs, hi, lo = muldiv("div $zero, $a0, $a1", x, y)
    check("div %d/%d (truncating, remainder the dividend's sign)" % (s32(x), s32(y)), (hi, lo), (u32(r_), u32(q)))
    excs, hi, lo = muldiv("divu $zero, $a0, $a1", x, y)
    check("divu %x/%x" % (x, y), (hi, lo), (x % y, x // y))
# by zero, and the one signed overflow: the R3000A's results
for x, lo_want in ((5, 0xFFFFFFFF), (0, 0xFFFFFFFF), (u32(-5), 1), (0x80000000, 1)):
    excs, hi, lo = muldiv("div $zero, $a0, $a1", x, 0)
    check("div %d/0: no exception" % s32(x), excs, [-1, -1, -1])
    check("div %d/0: hi the dividend, lo by its sign" % s32(x), (hi, lo), (x, lo_want))
excs, hi, lo = muldiv("divu $zero, $a0, $a1", 0x87654321, 0)
check("divu by 0", (hi, lo), (0x87654321, 0xFFFFFFFF))
excs, hi, lo = muldiv("div $zero, $a0, $a1", 0x80000000, 0xFFFFFFFF)
check("div 0x80000000/-1", (hi, lo), (0, 0x80000000))
# MTHI/MTLO
m = M().start("mthi $a0\n mtlo $a1\n mfhi $t0\n mflo $t1\n", a0=0x1234, a1=0x5678)
m.step(4)
check("mthi/mtlo", (m.r("t0"), m.r("t1")), (0x1234, 0x5678))
# the interlock: MFHI waits for MULT's 12 clocks and DIV's 36
for src, gap, want in (("mult $a0, $a1", 0, 13), ("mult $a0, $a1", 10, 13), ("mult $a0, $a1", 11, 13),
                       ("mult $a0, $a1", 12, 14), ("div $zero, $a0, $a1", 0, 37),
                       ("div $zero, $a0, $a1", 35, 37), ("multu $a0, $a1", 5, 13)):
    m = M().start(src + "\n" + "nop\n" * gap + "mflo $t0\n", a0=6, a1=7)
    c0 = m.clk
    m.step(gap + 2)
    check("%s, %d nops, mflo: clocks" % (src, gap), m.clk - c0, want)

# ---- LWL/LWR/SWL/SWR at every offset ----
MEMW = bytes([0x10, 0x11, 0x12, 0x13])
REG0 = 0xA0B0C0D0
for k in range(4):
    # lwl: the bytes from k to the word's end into the register's top
    m = M().start("lwl $t0, %d($a0)\n nop\n nop\n" % k, a0=KSEG1 | DATA, t0=REG0)
    m.load(MEMW, DATA)
    m.step(3)
    want = (int.from_bytes(MEMW[k:], "big") << (8 * k)) | (REG0 & ((1 << (8 * k)) - 1))
    check("lwl +%d" % k, m.r("t0"), want)
    m = M().start("lwr $t0, %d($a0)\n nop\n nop\n" % k, a0=KSEG1 | DATA, t0=REG0)
    m.load(MEMW, DATA)
    m.step(3)
    want = int.from_bytes(MEMW[:k + 1], "big") | (REG0 & ~((1 << (8 * (k + 1))) - 1) & 0xFFFFFFFF)
    check("lwr +%d" % k, m.r("t0"), want)
    m = M().start("swl $t0, %d($a0)\n" % k, a0=KSEG1 | DATA, t0=REG0)
    m.load(MEMW, DATA)
    m.step()
    want = MEMW[:k] + REG0.to_bytes(4, "big")[:4 - k]
    check("swl +%d: memory" % k, m.word(DATA), int.from_bytes(want, "big"))
    check("swl +%d: one bus write of %d bytes at +%d" % (k, 4 - k, k),
          (lib.shim_writes(m.t), lib.shim_last_write_size(m.t), lib.shim_last_write_pa(m.t)), (1, 4 - k, DATA + k))
    m = M().start("swr $t0, %d($a0)\n" % k, a0=KSEG1 | DATA, t0=REG0)
    m.load(MEMW, DATA)
    m.step()
    want = REG0.to_bytes(4, "big")[3 - k:] + MEMW[k + 1:]
    check("swr +%d: memory" % k, m.word(DATA), int.from_bytes(want, "big"))
    check("swr +%d: one bus write of %d bytes at +0" % (k, k + 1),
          (lib.shim_writes(m.t), lib.shim_last_write_size(m.t), lib.shim_last_write_pa(m.t)), (1, k + 1, DATA))
# the unaligned store pair
for off in range(4):
    m = M().start("swl $t0, 0($a0)\n swr $t0, 3($a0)\n", a0=KSEG1 | DATA + off, t0=0x89ABCDEF)
    m.load(bytes(8), DATA)
    m.step(2)
    got = m.mem(DATA, 8)
    check("swl/swr pair at +%d" % off, got, bytes(off) + bytes.fromhex("89ABCDEF") + bytes(4 - off))
for src, size, ok in (("sh $t0, 1($a0)", 2, False), ("sh $t0, 2($a0)", 2, True), ("sw $t0, 2($a0)", 4, False),
                      ("sb $t0, 3($a0)", 1, True)):
    m = M().start(src + "\n", a0=KSEG1 | DATA, t0=0x11223344)
    exc = m.step1()
    check(src + ": exception", exc, -1 if ok else ADES)
    if not ok:
        check(src + ": BadVAddr", m.badvaddr, KSEG1 | DATA + int(src.split(",")[1].split("(")[0]))
        check(src + ": nothing written", lib.shim_writes(m.t), 0)

# ---- Exceptions: ExcCode, EPC, BD, the KU/IE stack, the vector ----
def push(sr):
    return (sr & ~0x3F) | ((sr << 2) & 0x3C)


def exc_case(name, src, code, status=0, regs=None, steps=1, epc=KSEG1 | CODE, bd=0, vector=0x80000080,
             badvaddr=None, ce=None, setup=None, m=None):
    m = m or M(status=status)
    m.start(src, **(regs or {}))
    if setup:
        setup(m)
    sr = m.status
    excs = m.step(steps)
    check(name + ": ExcCode", excs[-1], code)
    check(name + ": Cause.ExcCode", (m.cause >> 2) & 31, code)
    check(name + ": EPC", m.epc, epc)
    check(name + ": BD", m.cause >> 31, bd)
    check(name + ": the KU/IE stack pushed", m.status, push(sr))
    check(name + ": PC the vector", m.pc, vector)
    if badvaddr is not None:
        check(name + ": BadVAddr", m.badvaddr, badvaddr)
    if ce is not None:
        check(name + ": CE", (m.cause >> 28) & 3, ce)
    return m


exc_case("syscall", "syscall 0x123\n", SYS)
exc_case("break", "break 5\n", BP)
exc_case("RI: major opcode 0x1F", ".word 0x7c000000\n", RI)
exc_case("RI: beql (MIPS II)", ".word 0x50000000\n", RI)
exc_case("RI: SPECIAL 0x01", ".word 0x00000001\n", RI)
exc_case("RI: SPECIAL 0x0F (sync)", ".word 0x0000000f\n", RI)
exc_case("RI: lwu (0x27)", ".word 0x9c000000\n", RI)
exc_case("CpU: COP1 with CU1 clear, in kernel mode", "mfc1 $t0, $f0\n", CPU, ce=1)
exc_case("CpU: lwc1 with CU1 clear", "lwc1 $f0, 0($zero)\n", CPU, ce=1)
exc_case("CpU: COP2", "mtc2 $t0, $5\n", CPU, ce=2)
exc_case("CpU: COP3", ".word 0x4c000000\n", CPU, ce=3)
exc_case("ov in a delay slot", "beq $zero, $zero, 1f\n add $t0, $a0, $a0\n nop\n1: nop\n", OV, regs=dict(a0=0x40000000),
         steps=2, bd=1)
exc_case("syscall in a not-taken branch's slot", "bne $zero, $zero, 1f\n syscall\n nop\n1: nop\n", SYS, steps=2, bd=1)
exc_case("syscall in jr's slot", "jr $a0\n syscall\n", SYS, regs=dict(a0=KSEG1 | 0x3000), steps=2, bd=1)
exc_case("BEV: the general vector in the PROM", "syscall\n", SYS, status=BEV, vector=0xBFC00180)
m = exc_case("AdEL: jr to an odd address faults on the fetch, after the slot",
             "jr $a0\n addiu $t0, $zero, 1\n", ADEL, regs=dict(a0=KSEG1 | 0x3002), steps=3,
             epc=KSEG1 | 0x3002, badvaddr=KSEG1 | 0x3002)
check("AdEL after jr: the slot ran", m.r("t0"), 1)
exc_case("AdEL: lh misaligned", "lh $t0, 3($a0)\n", ADEL, regs=dict(a0=KSEG1 | DATA), badvaddr=KSEG1 | DATA + 3)
exc_case("AdES: sw misaligned in a delay slot", "j 0x3000\n sw $t0, 1($a0)\n", ADES, regs=dict(a0=KSEG1 | DATA),
         steps=2, bd=1, badvaddr=KSEG1 | DATA + 1)
m = exc_case("IBE: a fetch from nowhere", "jr $a0\n nop\n", IBE, regs=dict(a0=KSEG1 | 0x08000000), steps=3,
             epc=KSEG1 | 0x08000000)
check("IBE: BadVAddr untouched", m.badvaddr, 0)
exc_case("DBE: a load from nowhere", "lw $t0, 0($a0)\n", DBE, regs=dict(a0=KSEG1 | 0x08000000))
exc_case("DBE in a delay slot", "j 0x3000\n lbu $t0, 0($a0)\n", DBE, regs=dict(a0=KSEG1 | 0x08000000), steps=2, bd=1)
m = M().start("sw $t0, 0($a0)\n", a0=KSEG1 | 0x08000000)
check("a store to nowhere: no exception (the write buffer's)", m.step1(), -1)
check("a store to nowhere: reached the bus", lib.shim_bad_writes(m.t), 1)

# Interrupts: the six inputs and the two software bits, IM, IEc
for line in range(6):
    m = M(status=IEC | (0x400 << line)).start("nop\nnop\n")
    lib.shim_set_irq(m.t, 1 << line)
    check("Int%d: Cause.IP" % line, (m.cause >> 10) & 63, 1 << line)
    exc_case("Int%d" % line, "nop\n", INT, m=m)
    check("Int%d: IP still showing" % line, (m.cause >> 10) & 63, 1 << line)
m = M(status=0xFF00).start("nop\n")
lib.shim_set_irq(m.t, 0x3F)
check("IEc clear: no interrupt", m.step1(), -1)
m = M(status=IEC | 0xFB00).start("nop\n")
lib.shim_set_irq(m.t, 1)
check("IM bit clear: no interrupt", m.step1(), -1)
check("IM bit clear: IP shows it anyway", (m.cause >> 10) & 1, 1)
m = M(status=IEC | 0x200).start("addiu $t0, $zero, 0x200\n mtc0 $t0, $13\n nop\n nop\n")
excs = m.step(3)
check("software interrupt: after the mtc0", excs, [-1, -1, INT])
check("software interrupt: EPC the next instruction", m.epc, KSEG1 | CODE + 8)
check("software interrupt: Cause's bit kept", m.cause & 0x300, 0x200)
m = M(status=IEC | 0x400).start("beq $zero, $zero, 1f\n nop\n nop\n1: nop\n")
m.step()
lib.shim_set_irq(m.t, 1)
check("interrupt before a delay slot: Int", m.step1(), INT)
check("interrupt before a delay slot: EPC the branch", m.epc, KSEG1 | CODE)
check("interrupt before a delay slot: BD", m.cause >> 31, 1)

# ---- The KU/IE stack and RFE ----
for low in (0b000000, 0b111101, 0b101101, 0b010000, 0b110001):  # (KUc 0: kernel code in kseg1)
    m = M(status=0xFF00 | low).start("rfe\n")
    m.step()
    check("rfe from %s" % bin(low), m.status & 0x3F, (low & 0x30) | ((low >> 2) & 0x0F))
    m = M(status=0xFF00 | low).start("syscall\n")
    m.step()
    check("exception from %s" % bin(low), m.status & 0x3F, (low << 2) & 0x3C)
# nested: two exceptions then two RFEs give back the start
m = M(status=0b000101).start("syscall\n")
m.step()
m.load(assemble("break\n"), 0x80)
m.step()
check("nested: the stack twice", m.status & 0x3F, 0b010000)
m.load(assemble("rfe\n rfe\n"), 0x80)
lib.shim_set_pc(m.t, 0x80000080)
m.step(2)
check("nested: two rfes (the old pair stays)", m.status & 0x3F, 0b010101)

# A user program through the TLB: syscall, the handler's jr/rfe back into user mode
USER = 0x00400000
HANDLER = """
    mfc0 $k1, $14
    nop
    addiu $k1, $k1, 4
    addiu $s0, $s0, 1
    mfc0 $s1, $12
    jr $k1
    rfe
"""
m = M()
m.load(assemble(HANDLER), 0x80)
m.load(assemble("addiu $t0, $zero, 7\n syscall\n addiu $t1, $zero, 9\n lui $t2, 0x8000\n lw $t3, 0($t2)\n"), 0x5000)
lib.shim_set_tlb(m.t, 8, USER, 0x5000 | 0x200 | 0x400)
lib.shim_set_status_raw(m.t, KUP | IEP | 0xFF00)
lib.shim_set_pc(m.t, 0xBFC00000)
m.load(assemble("lui $k0, 0x40\n jr $k0\n rfe\n"), ROM)
m.step(3)
check("into user mode: KUc", m.status & 3, KUC | IEC)
check("into user mode: pc", m.pc, USER)
excs = []
for _ in range(20):
    excs.append(m.step1())
    if m.pc == USER + 12:
        break
check("user syscall: Sys", SYS in excs, True)
check("user syscall: the handler ran in kernel mode", m.r("s1") & 0x3F, (KUC | IEC) << 2)
check("user syscall: back in user mode", m.status & 3, KUC | IEC)
check("user syscall: past the syscall", (m.r("t0"), m.r("t1")), (7, 9))
# an interrupt pending as rfe returns to a user page not in the TLB: the
# fetch's miss comes first (interrupts are taken in the ALU stage, which an
# instruction reaches only once fetched: IRIX 5.3's interrupt handler reads
# the instruction at EPC through k0, which a refill would overwrite)
m2 = M()
lib.shim_set_status_raw(m2.t, KUP | IEP | 0xFF00)
lib.shim_set_pc(m2.t, 0xBFC00000)
m2.load(assemble("lui $k0, 0x50\n jr $k0\n rfe\n"), ROM)
lib.shim_set_irq(m2.t, 1)
excs = m2.step(4)
check("interrupt at an unmapped user page: its fetch's miss first", excs[3], TLBL)
check("interrupt at an unmapped user page: the UTLB vector", m2.pc, 0x80000000)
check("interrupt at an unmapped user page: EPC the user instruction", m2.epc, 0x00500000)
lib.shim_set_tlb(m2.t, 9, 0x00500000, 0x5000 | 0x200)
lib.shim_set_status_raw(m2.t, KUC | IEC | 0xFF00)
lib.shim_set_pc(m2.t, 0x00500000)
check("interrupt at a mapped user page: Int", m2.step1(), INT)
check("interrupt at a mapped user page: EPC", m2.epc, 0x00500000)
m.step(1)
check("user mode: kseg0 load: AdEL", m.step1(), ADEL)
check("user mode: BadVAddr", m.badvaddr, 0x80000000)
m = M(status=KUC).start("nop\n")
check("user mode: a fetch from kseg1: AdEL", m.step1(), ADEL)
check("user mode: its BadVAddr", m.badvaddr, KSEG1 | CODE)
m = M(status=KUC)
m.load(assemble("sw $t0, 0($a0)\n mfc0 $t0, $12\n"), 0x5000)
lib.shim_set_tlb(m.t, 8, USER, 0x5000 | 0x600)
lib.shim_set_pc(m.t, USER)
m.r("a0", 0xC0000000)
check("user mode: kseg2 store: AdES (not a TLB miss)", m.step1(), ADES)
lib.shim_set_status_raw(m.t, KUC)
lib.shim_set_pc(m.t, USER + 4)
check("user mode: mfc0 without CU0: CpU", m.step1(), CPU)
check("user mode: CE 0", (m.cause >> 28) & 3, 0)
lib.shim_set_status_raw(m.t, KUC | CU0)
lib.shim_set_pc(m.t, USER + 4)
check("user mode: mfc0 with CU0", m.step1(), -1)

# ---- Reset ----
m = M(status=0xFF00 | ISC | SWC).start("nop\nnop\n")
m.step(2)
lib.shim_set_status_raw(m.t, 0xFF00 | ISC | SWC | KUC | IEC)
lib.shim_reset(m.t)
check("reset: pc", m.pc, 0xBFC00000)
check("reset: EPC the pc it interrupted", m.epc, KSEG1 | CODE + 8)
check("reset: BEV set; SwC, KUc, IEc, TS clear; IsC and IM kept", m.status, BEV | ISC | 0xFF00)
check("reset: Random 63", m.cp0(1) >> 8, 63)
check("PRId", m.cp0(15), 0x0230)

# ---- CP0's registers: what writes keep ----
m = M()
m.cp0(0, 0xFFFFFFFF)
check("Index: 13:8 writable, P only tlbp's", m.cp0(0), 0x3F00)
m.cp0(2, 0xFFFFFFFF)
check("EntryLo: 7:0 read 0", m.cp0(2), 0xFFFFFF00)
m.cp0(10, 0xFFFFFFFF)
check("EntryHi: 5:0 read 0", m.cp0(10), 0xFFFFFFC0)
m.cp0(4, 0xFFFFFFFF)
check("Context: only PTEBase writable", m.cp0(4), 0xFFE00000)
m.cp0(13, 0xFFFFFFFF)
check("Cause: only the software bits writable", m.cause, 0x300)
m.cp0(12, 0xFFFFFFFF)
check("Status: TS read only, PE written 1 clears", m.status, 0xF24FFF3F)
m.cp0(8, 0x1234)
m.cp0(14, 0x1234)
m.cp0(15, 0x1234)
check("BadVAddr, EPC, PRId: read only", (m.badvaddr, m.epc, m.cp0(15)), (0, 0, 0x0230))
check("reserved CP0 registers read 0", [m.cp0(n) for n in (3, 5, 6, 7, 9, 11, 16, 31)], [0] * 8)

# ---- The TLB ----
m = M().start("tlbwi\n mtc0 $zero, $10\n mtc0 $zero, $2\n tlbr\n nop\n")
m.cp0(0, 5 << 8)
m.cp0(10, 0x12345FC0 | 0x3F)
m.cp0(2, 0xABCDEFFF)
m.step(4)
check("tlbwi: the entry", (lib.shim_tlb_hi(m.t, 5), lib.shim_tlb_lo(m.t, 5)), (0x12345FC0, 0xABCDEF00))
check("tlbr: EntryHi, EntryLo", (m.cp0(10), m.cp0(2)), (0x12345FC0, 0xABCDEF00))
for asid, g, hit in ((5, 0, True), (6, 0, False), (6, 1, True)):
    m = M().start("tlbp\n nop\n")
    lib.shim_set_tlb(m.t, 9, 0x00400000 | 5 << 6, 0x200 | (0x100 if g else 0))
    m.cp0(0, 3 << 8)
    m.cp0(10, 0x00400000 | asid << 6)
    m.step()
    check("tlbp asid %d g %d" % (asid, g), m.cp0(0), (9 << 8) if hit else (0x80000000 | 3 << 8))
m = M().start("tlbp\n tlbp\n")
m.cp0(10, 0x00400000)
m.step()
check("tlbp miss: P", m.cp0(0) >> 31, 1)
lib.shim_set_tlb(m.t, 20, 0x00400000, 0)
m.step()
check("tlbp hit after a miss: P clear, the index", m.cp0(0), 20 << 8)
# Random: 63 at reset, one down a clock, 8 to 63
m = M()
c0 = m.clk
for d, want in ((0, 63), (1, 62), (55, 8), (56, 63), (57, 62), (56 * 1000 + 3, 60)):
    lib.shim_set_clk(m.t, c0 + d)
    check("Random %d clocks after reset" % d, m.cp0(1), want << 8)
import random as _random
rng = _random.Random(5)
seen = set()
for k in range(400):
    m = M().start("tlbwr\n")
    lib.shim_set_clk(m.t, m.clk + rng.randrange(1 << 20))
    m.cp0(10, (0x1000 + k) << 12)
    m.step()
    e = [i for i in range(64) if lib.shim_tlb_hi(m.t, i) == (0x1000 + k) << 12]
    if len(e) == 1:
        seen.add(e[0])
check("tlbwr: only entries 8-63", (min(seen), max(seen)), (8, 63))
m = M().start("tlbwr\n")
lib.shim_set_clk(m.t, m.clk + 10)
m.cp0(10, 0x77777000)
m.step()
check("tlbwr: the entry Random names (fetch's clock)", lib.shim_tlb_hi(m.t, 63 - 11), 0x77777000)

# the UTLB refill through [R30xx] ch. 6's handler; Context's PTEBase in kseg0
REFILL = """
    mfc0 $k0, $4
    mfc0 $k1, $14
    lw $k0, 0($k0)
    nop
    mtc0 $k0, $2
    nop
    tlbwr
    jr $k1
    rfe
"""
m = M(status=IEC | 0xFF00)
m.load(assemble(REFILL), 0x0)
m.start("lui $a0, 0x40\n lw $t0, 0x10($a0)\n nop\n addu $t1, $t0, $zero\n sw $t1, 0x14($a0)\n break\n")
m.cp0(4, 0x80200000)
m.set_word(0x200000 + (USER >> 12) * 4, 0x3000 | 0x200 | 0x400)
m.set_word(0x3010, 0x5EED)
excs = []
while m.pc != 0x80000080 and len(excs) < 50:
    excs.append(m.step1())
check("refill: one TLBL through the UTLB vector, then the break", [e for e in excs if e != -1], [TLBL, BP])
check("refill: the load retried", m.r("t1"), 0x5EED)
check("refill: the store through the new entry", m.word(0x3014), 0x5EED)
check("refill: SR back (IEc on before the break)", (m.status >> 2) & 3, IEC)
check("refill: EntryHi the VPN", m.cp0(10), USER)
check("refill: Context", m.cp0(4), 0x80200000 | (USER >> 10))
check("refill: BadVAddr", m.badvaddr, USER + 0x10)
# the same miss in kseg2: the general vector
exc_case("kseg2 miss: TLBL, general vector", "lw $t0, 0($a0)\n", TLBL, regs=dict(a0=0xC0001234),
         badvaddr=0xC0001234)
m = exc_case("kuseg miss: UTLB vector", "lw $t0, 0($a0)\n", TLBL, regs=dict(a0=0x00401234), vector=0x80000000,
             badvaddr=0x00401234)
check("kuseg miss: Context's BadVPN", m.cp0(4) & 0x1FFFFC, (0x00401234 >> 12) << 2)
m = M(status=BEV)
m.cp0(10, 7 << 6)
m = exc_case("kuseg store miss: TLBS, BEV's UTLB vector", "sw $t0, 0($a0)\n", TLBS, regs=dict(a0=0x7FFFF000),
             vector=0xBFC00100, m=m)
check("kuseg miss: EntryHi's ASID kept", m.cp0(10), 0x7FFFF000 | 7 << 6)
m = M()
lib.shim_set_tlb(m.t, 12, USER, 0x3000 | 0x400)
exc_case("invalid entry: TLBL, general vector", "lw $t0, 0($a0)\n", TLBL, regs=dict(a0=USER + 8), badvaddr=USER + 8,
         m=m)
m = M()
lib.shim_set_tlb(m.t, 12, USER, 0x3000 | 0x200)
m = exc_case("store without D: Mod", "sw $t0, 0($a0)\n", MOD, regs=dict(a0=USER + 8), badvaddr=USER + 8, m=m)
check("Mod: EntryHi", m.cp0(10), USER)
check("Mod: nothing written", lib.shim_writes(m.t), 0)
m = M()
lib.shim_set_tlb(m.t, 12, 0xC0000000, 0x3000 | 0x200)
m.start("lw $t0, 4($a0)\n nop\n", a0=0xC0000000)
m.set_word(0x3004, 0x4242)
m.step(2)
check("kseg2 through the TLB", m.r("t0"), 0x4242)
m = M()
lib.shim_set_tlb(m.t, 12, USER | 3 << 6, 0x3000 | 0x200)
m.cp0(10, 5 << 6)
exc_case("another ASID's entry: a miss", "lw $t0, 0($a0)\n", TLBL, regs=dict(a0=USER), vector=0x80000000, m=m)
m = M()
lib.shim_set_tlb(m.t, 12, USER | 3 << 6, 0x3000 | 0x300)
m.cp0(10, 5 << 6)
m.start("lw $t0, 0($a0)\n", a0=USER)
check("a global entry: any ASID", m.step1(), -1)
m = M()
lib.shim_set_tlb(m.t, 12, USER, 0x3000 | 0x200)
m = exc_case("a fetch miss in a delay slot", "jr $a0\n lw $t0, 0($a1)\n", TLBL, regs=dict(a0=USER, a1=0x00800000),
             steps=2, bd=1, vector=0x80000000, badvaddr=0x00800000, m=m)
# two matching entries: TLB shutdown, then nothing maps
m = M()
lib.shim_set_tlb(m.t, 12, USER, 0x3000 | 0x600)
lib.shim_set_tlb(m.t, 40, USER, 0x4000 | 0x600)
m.start("lw $t0, 0($a0)\n", a0=USER)
check("duplicate entries: an exception", m.step1(), TLBL)
check("duplicate entries: TS", (m.status & TS) != 0, True)
lib.shim_set_tlb(m.t, 40, 0x00800000, 0)
m.start("lw $t0, 0($a0)\n", a0=USER)
check("after shutdown: still nothing maps", m.step1(), TLBL)
lib.shim_reset(m.t)
check("reset clears TS", m.status & TS, 0)
# two entries alike in every bit: one mapping, no shutdown (IRIX 5.3 makes such pairs)
m = M()
lib.shim_set_tlb(m.t, 1, USER, 0x3000 | 0x600)
lib.shim_set_tlb(m.t, 40, USER, 0x3000 | 0x600)
m.start("lw $t0, 0($a0)\n", a0=USER)
check("identical entries: the load maps", m.step1(), -1)
check("identical entries: no TS", (m.status & TS) != 0, False)

# ---- The caches ----
def until_break(m, limit=200000):
    for _ in range(limit):
        if m.step1() == BP:
            return True
    return False


# [R30xx] ch. 5's _size_cache (IDT/sim), MIPS I without macros: MINCACHE 512, MAXCACHE 256 KB
SIZE_CACHE = """
    mfc0 $t0, $12
    lui $t3, 0x10
    nor $t3, $t3, $zero
    and $t0, $t0, $t3
    lui $t3, 1
    or $v0, $t0, $t3
    mtc0 $v0, $12
    addu $v0, $zero, $zero
    lui $v1, 0xa5a5
    ori $v1, $v1, 0xa5a5
    lui $t4, 0x8000
    sw $v1, 0($t4)
    lw $t1, 0($t4)
    nop
    mfc0 $t2, $12
    nop
    lui $t3, 8
    and $t2, $t2, $t3
    bne $t2, $zero, 3f
    nop
    bne $v1, $t1, 3f
    nop
    addiu $v0, $zero, 0x200
    lui $t6, 4
1:  addu $t5, $t4, $v0
    sw $zero, 0($t5)
    sll $v0, $v0, 1
    slt $t7, $t6, $v0
    beq $t7, $zero, 1b
    nop
    addiu $v0, $zero, -1
    sw $v0, 0($t4)
    addiu $v0, $zero, 0x200
2:  addu $t5, $t4, $v0
    lw $v1, 0($t5)
    nop
    bne $v1, $zero, 3f
    nop
    sll $v0, $v0, 1
    slt $t7, $t6, $v0
    beq $t7, $zero, 2b
    nop
    addu $v0, $zero, $zero
3:  mtc0 $t0, $12
    break
"""
for ikb, dkb in ((32, 32), (4, 16), (64, 8), (0, 0)):
    m = M(icache=ikb, dcache=dkb).start(SIZE_CACHE)
    until_break(m)
    check("size_cache: D-cache %d KB" % dkb, m.r("v0"), dkb * 1024)
    check("size_cache: nothing on the bus while isolated", lib.shim_writes(m.t), 0)
    m = M(icache=ikb, dcache=dkb, status=SWC).start(SIZE_CACHE)
    until_break(m)
    check("size_cache swapped: I-cache %d KB" % ikb, m.r("v0"), ikb * 1024)
    check("size_cache: SR back", m.status & (ISC | SWC), SWC)

# [R30xx] ch. 5's flush_cache: every word of both caches invalidated by byte stores
FLUSH_CACHE = """
    mfc0 $t3, $12
    nop
    lui $t4, 0x10
    nor $t4, $t4, $zero
    and $t3, $t3, $t4
    beq $t1, $zero, 2f
    nop
    lui $v0, 3
    mtc0 $v0, $12
    lui $t0, 0x8000
    or $t1, $t0, $t1
1:  sb $zero, 0($t0)
    sb $zero, 4($t0)
    sb $zero, 8($t0)
    sb $zero, 12($t0)
    sb $zero, 16($t0)
    sb $zero, 20($t0)
    sb $zero, 24($t0)
    addiu $t0, $t0, 32
    bne $t0, $t1, 1b
    sb $zero, -4($t0)
2:  lui $v0, 1
    mtc0 $v0, $12
    nop
    beq $t2, $zero, 4f
    nop
    lui $t0, 0x8000
    or $t2, $t0, $t2
3:  sb $zero, 0($t0)
    sb $zero, 4($t0)
    sb $zero, 8($t0)
    sb $zero, 12($t0)
    sb $zero, 16($t0)
    sb $zero, 20($t0)
    sb $zero, 24($t0)
    addiu $t0, $t0, 32
    bne $t0, $t2, 3b
    sb $zero, -4($t0)
4:  mtc0 $t3, $12
    break
"""
m = M(icache=32, dcache=32)
m.start("1: lw $t0, 0($a0)\n addiu $a0, $a0, 4\n bne $a0, $a1, 1b\n nop\n break\n", seg=KSEG0,
        a0=KSEG0 | DATA, a1=KSEG0 | DATA + 64)
until_break(m)
check("cached loop: D entries filled", lib.shim_cache_tag(m.t, 1, DATA >> 2), DATA | 1)
check("cached loop: I entries filled", lib.shim_cache_tag(m.t, 0, CODE >> 2), CODE | 1)
check("cached loop: each word fetched once", lib.shim_fetches(m.t), 5)
check("cached loop: each data word read once", lib.shim_reads(m.t), 16)
m.start(FLUSH_CACHE, at=0x4000, t1=32768, t2=32768)
until_break(m)
check("flush_cache: every I-cache entry invalid", sum(1 for i in range(8192) if lib.shim_cache_tag(m.t, 0, i)), 0)
check("flush_cache: every D-cache entry invalid", sum(1 for i in range(8192) if lib.shim_cache_tag(m.t, 1, i)), 0)
check("flush_cache: nothing written to memory", lib.shim_writes(m.t), 0)

# CM: an isolated load hits or misses on the tag, returns the data either way
m = M(icache=32, dcache=32)
m.set_word(DATA, 0x11111111)
m.start("""
    lw $t0, 0($a0)
    lui $t9, 1
    mtc0 $t9, $12
    nop
    lw $t1, 0($a0)
    nop
    mfc0 $t2, $12
    lw $t3, 0($a1)
    nop
    mfc0 $t4, $12
    lw $t5, 0($a2)
    nop
    mfc0 $t6, $12
    mtc0 $zero, $12
    nop
    break
""", a0=KSEG0 | DATA, a1=KSEG0 | DATA + 0x8000, a2=KSEG1 | DATA)
until_break(m)
check("isolated load of a cached word: its data", m.r("t1"), 0x11111111)
check("... CM 0 (hit)", m.r("t2") & CM, 0)
check("isolated load, same index, other tag: the cache's data", m.r("t3"), 0x11111111)
check("... CM 1 (miss)", m.r("t4") & CM, CM)
check("isolated load through kseg1: the cache too, CM 0", (m.r("t5"), m.r("t6") & CM), (0x11111111, 0))
check("isolated loads: one bus read (the fill)", lib.shim_reads(m.t), 1)
# isolated stores: a word writes data and tag, a byte invalidates; no bus write
m = M(icache=32, dcache=32)
m.start("lui $t9, 1\n mtc0 $t9, $12\n nop\n sw $a1, 0($a0)\n sb $a1, 4($a0)\n sh $a1, 8($a0)\n mtc0 $zero, $12\n break\n",
        a0=KSEG1 | DATA, a1=0x5A5A5A5A)
m.set_word(DATA + 4, 0)
until_break(m)
check("isolated sw: the entry", (lib.shim_cache_tag(m.t, 1, DATA >> 2), lib.shim_cache_data(m.t, 1, DATA >> 2)),
      (DATA | 1, 0x5A5A5A5A))
check("isolated sb, sh: invalidated", (lib.shim_cache_tag(m.t, 1, (DATA + 4) >> 2),
                                       lib.shim_cache_tag(m.t, 1, (DATA + 8) >> 2)), (0, 0))
check("isolated stores: no bus write", lib.shim_writes(m.t), 0)
check("isolated stores: memory untouched", m.word(DATA), 0)
# write-through, stale data after an uncached store, invalidation
m = M(icache=32, dcache=32)
m.set_word(DATA, 0x0000AAAA)
m.start("""
    lw $t0, 0($a0)
    nop
    sw $a2, 0($a1)
    lw $t1, 0($a0)
    lui $t9, 1
    mtc0 $t9, $12
    nop
    sb $zero, 0($a0)
    mtc0 $zero, $12
    nop
    lw $t2, 0($a0)
    nop
    break
""", a0=KSEG0 | DATA, a1=KSEG1 | DATA, a2=0x0000BBBB)
until_break(m)
check("stale: the cached word after an uncached store", m.r("t1"), 0x0000AAAA)
check("stale: memory has the new one", m.word(DATA), 0x0000BBBB)
check("stale: after invalidation, memory's", m.r("t2"), 0x0000BBBB)
check("stale: two bus reads (fill, refill)", lib.shim_reads(m.t), 2)
# partial stores: a hit merges (and writes the bytes through), a miss leaves the cache alone
m = M(icache=32, dcache=32)
m.set_word(DATA, 0x11223344)
m.set_word(DATA + 0x100, 0x55667788)
m.start("""
    lw $t0, 0($a0)
    nop
    sb $a2, 1($a0)
    lw $t1, 0($a0)
    sh $a2, 0x102($a0)
    sw $a2, 0x200($a0)
    lw $t2, 0x200($a0)
    nop
    break
""", a0=KSEG0 | DATA, a2=0x9999EEFF)
until_break(m)
check("partial store hit: merged in the cache", m.r("t1"), 0x11FF3344)
check("partial store hit: written through", m.word(DATA), 0x11FF3344)
check("partial store hit: the line kept, merged", (lib.shim_cache_tag(m.t, 1, DATA >> 2),
                                                   lib.shim_cache_data(m.t, 1, DATA >> 2)), (DATA | 1, 0x11FF3344))
check("partial store miss: the cache left alone", lib.shim_cache_tag(m.t, 1, (DATA + 0x100) >> 2), 0)
check("partial store miss: memory written", m.word(DATA + 0x100), 0x5566EEFF)
check("word store miss: the line allocated", lib.shim_cache_tag(m.t, 1, (DATA + 0x200) >> 2), (DATA + 0x200) | 1)
check("word store miss: the load hits", (m.r("t2"), lib.shim_reads(m.t)), (0x9999EEFF, 1))
# block refill: 4 words a miss
m = M(icache=32, dcache=32, iblock=4, dblock=4)
for k in range(4):
    m.set_word(DATA + 4 * k, 0xA0B0C0D0 + k)
m.start("lw $t0, 4($a0)\n lw $t1, 12($a0)\n lbu $t2, 3($a0)\n lb $t3, 0($a0)\n lh $t4, 10($a0)\n nop\n break\n",
        seg=KSEG0, a0=KSEG0 | DATA)
until_break(m)
check("block refill: one miss reads 4 words", lib.shim_reads(m.t), 4)
check("block refill: the others hit; bytes and halves from cached words",
      (m.r("t0"), m.r("t1"), m.r("t2"), m.r("t3"), m.r("t4")), (0xA0B0C0D1, 0xA0B0C0D3, 0xD0, 0xFFFFFFA0, 0xFFFFC0D2))
check("block refill: fetches by 4", lib.shim_fetches(m.t), 8)
# uncached fetches every time; N's pages uncached
m = M(icache=32, dcache=32)
m.start("1: addiu $t0, $t0, 1\n bne $t0, $a0, 1b\n nop\n break\n", a0=3)
until_break(m)
check("kseg1: every fetch on the bus", lib.shim_fetches(m.t), 3 * 3 + 1)
for n, want in ((0, 1), (1, 3)):
    m = M(icache=32, dcache=32)
    lib.shim_set_tlb(m.t, 8, USER, DATA | 0x200 | (0x800 if n else 0))
    m.start("lw $t0, 0($a0)\n lw $t0, 0($a0)\n lw $t0, 0($a0)\n break\n", a0=USER)
    until_break(m)
    check("TLB N %d: bus reads" % n, lib.shim_reads(m.t), want)
# software writes the I-cache: isolated and swapped, a word; then fetched from there, not memory
m = M(icache=32, dcache=32)
m.load(assemble("addiu $v0, $zero, 1\n break\n"), 0x6000)
m.start("""
    lui $t9, 3
    mtc0 $t9, $12
    nop
    sw $a1, 0($a0)
    mtc0 $zero, $12
    nop
    jr $a0
    nop
""", a0=KSEG0 | 0x6000, a1=0x24020002)
until_break(m)
check("an I-cache entry written while swapped: executed", m.r("v0"), 2)
check("... memory not written", m.word(0x6000), 0x24020001)
# no caches: isolated loads miss, stores vanish
m = M()
m.start("lui $t9, 1\n mtc0 $t9, $12\n nop\n sw $a0, 0($a1)\n lw $t0, 0($a1)\n nop\n mfc0 $t1, $12\n mtc0 $zero, $12\n break\n",
        a0=5, a1=KSEG1 | DATA)
until_break(m)
check("no cache: isolated CM 1", m.r("t1") & CM, CM)
check("no cache: nothing on the bus", lib.shim_writes(m.t), 0)

# ---- The R3010 ----
UNIMP = 1 << 17
X_I, X_U, X_O, X_Z, X_V = 1, 2, 4, 8, 16


def fs(x):
    return struct.unpack(">I", struct.pack(">f", x))[0]


def fd(x):
    return struct.unpack(">Q", struct.pack(">d", x))[0]


def fpu(src, fcr31=0, status=CU1, regs=None, f=None, steps=None):
    m = M(fpu=True, status=status)
    lib.shim_set_fcr31(m.t, fcr31)
    for r_, v in (f or {}).items():
        lib.shim_set_fpr(m.t, r_, v)
    m.start(src, **(regs or {}))
    excs = m.step(steps or src.count("\n"))
    return m, excs


def dget(m, r_):
    return lib.shim_fpr(m.t, r_ + 1) << 32 | lib.shim_fpr(m.t, r_)


def dset(f, r_, v):
    f[r_] = v & 0xFFFFFFFF
    f[r_ + 1] = v >> 32


m, _ = fpu("cfc1 $t0, $0\n nop\n cfc1 $t1, $31\n nop\n", fcr31=0x00000003)
check("FCR0: the R3010's", m.r("t0"), 0x0340)
check("FCR31", m.r("t1"), 3)
m = M(status=CU1).start("cfc1 $t0, $0\n nop\n")
m.step(2)
check("no FPU: FCR0 reads 0", m.r("t0"), 0)
m, _ = fpu("cfc1 $t0, $31\n addu $t1, $t0, $zero\n addu $t2, $t0, $zero\n", fcr31=0x800003, regs=dict(t0=7))
check("cfc1's delay", (m.r("t1"), m.r("t2")), (7, 0x800003))
m, _ = fpu("mfc1 $t0, $f3\n addu $t1, $t0, $zero\n addu $t2, $t0, $zero\n", regs=dict(t0=7), f={3: 0x40490FDB})
check("mfc1's delay", (m.r("t1"), m.r("t2")), (7, 0x40490FDB))
m, _ = fpu("mtc1 $a0, $f7\n ctc1 $a1, $31\n", regs=dict(a0=0x3F800000, a1=0xFFFFFFFF))
check("mtc1", lib.shim_fpr(m.t, 7), 0x3F800000)
check("ctc1: FCR31's writable bits", lib.shim_fcr31(m.t), 0x0083FFFF)

for name, op, x, y, want in (("add.s", 0, 1.5, 2.25, 3.75), ("sub.s", 1, 1.5, 2.25, -0.75),
                             ("mul.s", 2, 1.5, -2.25, -3.375), ("div.s", 3, 3.75, 1.5, 2.5)):
    word = 0x46000000 | 0x10 << 21 | 4 << 16 | 2 << 11 | 0 << 6 | op
    m, excs = fpu(".word 0x%08x\n" % word, f={2: fs(x), 4: fs(y)})
    check(name + ": result", lib.shim_fpr(m.t, 0), fs(want))
    check(name + ": exact: no cause, no flags", lib.shim_fcr31(m.t), 0)
for name, op, x, y in (("add.d", 0, 1.1, 2.2), ("sub.d", 1, 1e300, -3.5e299), ("mul.d", 2, 1.0 / 3, 3.0),
                       ("div.d", 3, 1.0, 3.0)):
    f = {}
    dset(f, 2, fd(x))
    dset(f, 4, fd(y))
    m, excs = fpu("%s $f0, $f2, $f4\n" % name, f=f)
    want = [x + y, x - y, x * y, x / y][op]
    check(name + ": result (the pair, low word even)", dget(m, 0), fd(want))
    exact = [Fraction(x) + Fraction(y), Fraction(x) - Fraction(y), Fraction(x) * Fraction(y),
             Fraction(x) / Fraction(y)][op] == Fraction(want)
    check(name + ": inexact: Cause and Flags", lib.shim_fcr31(m.t), 0 if exact else X_I << 12 | X_I << 2)
m, _ = fpu("abs.s $f0, $f2\n neg.s $f1, $f2\n mov.s $f3, $f2\n neg.d $f4, $f6\n mov.d $f8, $f6\n",
           f={2: fs(-2.5), 6: 0, 7: 0x40000000})
check("abs.s, neg.s, mov.s", [lib.shim_fpr(m.t, r_) for r_ in (0, 1, 3)], [fs(2.5), fs(2.5), fs(-2.5)])
check("neg.d, mov.d", (dget(m, 4), dget(m, 8)), (0xC000000000000000, 0x4000000000000000))
# compares and bc1t/bc1f
for cond, x, y, want in (("eq", 1.0, 1.0, 1), ("eq", 1.0, 2.0, 0), ("lt", 1.0, 2.0, 1), ("lt", 2.0, 1.0, 0),
                         ("le", 2.0, 2.0, 1), ("olt", -1.0, 1.0, 1), ("ole", 3.0, 2.0, 0), ("f", 1.0, 1.0, 0),
                         ("ueq", 1.0, 1.0, 1), ("ngt", 1.0, 2.0, 1), ("un", 1.0, 2.0, 0), ("seq", 0.0, -0.0, 1)):
    m, excs = fpu("c.%s.s $f2, $f4\n nop\n bc1t 1f\n nop\n addiu $t0, $zero, 1\n1: nop\n" % cond,
                  f={2: fs(x), 4: fs(y)}, steps=5)
    check("c.%s.s %g %g: C" % (cond, x, y), lib.shim_fcr31(m.t) >> 23 & 1, want)
    check("c.%s.s %g %g: bc1t" % (cond, x, y), m.r("t0"), 0 if want else 1)
f = {}
dset(f, 2, fd(1.0))
dset(f, 4, fd(1.5))
m, _ = fpu("c.lt.d $f2, $f4\n nop\n bc1f 1f\n nop\n addiu $t0, $zero, 1\n1: nop\n", f=f, steps=5)
check("c.lt.d, bc1f not taken", m.r("t0"), 1)
# conversions and the rounding modes
for rm, x, want in ((0, 2.5, 2), (1, 2.5, 2), (2, 2.5, 3), (3, 2.5, 2), (0, -2.5, -2), (1, -2.5, -2), (2, -2.5, -2),
                    (3, -2.5, -3), (0, 3.5, 4), (0, -7.0, -7), (1, 1e9, 1000000000)):
    m, _ = fpu("cvt.w.s $f0, $f2\n", fcr31=rm, f={2: fs(x)})
    check("cvt.w.s %g RM %d" % (x, rm), lib.shim_fpr(m.t, 0), u32(want))
    check("cvt.w.s %g RM %d: inexact" % (x, rm), (lib.shim_fcr31(m.t) >> 12) & 1, 0 if x == int(x) else 1)
f = {}
dset(f, 2, fd(-1234.75))
m, _ = fpu("cvt.w.d $f0, $f2\n cvt.s.d $f4, $f2\n cvt.d.w $f6, $f8\n cvt.s.w $f10, $f8\n cvt.d.s $f12, $f14\n",
           fcr31=1, f={**f, 8: u32(-5), 14: fs(0.1)})
check("cvt.w.d RZ", lib.shim_fpr(m.t, 0), u32(-1234))
check("cvt.s.d", lib.shim_fpr(m.t, 4), fs(-1234.75))
check("cvt.d.w", dget(m, 6), fd(-5.0))
check("cvt.s.w", lib.shim_fpr(m.t, 10), fs(-5.0))
check("cvt.d.s exact", dget(m, 12), fd(struct.unpack(">f", struct.pack(">f", 0.1))[0]))
m, _ = fpu("cvt.s.w $f0, $f2\n", fcr31=2, f={2: 16777217})
check("cvt.s.w rounds by RM (up)", lib.shim_fpr(m.t, 0), fs(16777218.0))
# overflow: the largest number or an infinity by the rounding mode; O and I
MAXS = 0x7F7FFFFF
for rm, want in ((0, 0x7F800000), (1, MAXS), (2, 0x7F800000), (3, MAXS)):
    m, _ = fpu("mul.s $f0, $f2, $f2\n", fcr31=rm, f={2: MAXS})
    check("overflow RM %d: result" % rm, lib.shim_fpr(m.t, 0), want)
    check("overflow RM %d: cause O|I, flags O|I" % rm, lib.shim_fcr31(m.t) & 0x1F07C, (X_O | X_I) << 12 | (X_O | X_I) << 2)
# what the R3010 leaves to software: UnImp, the destination kept, the interrupt
for name, src, f in (("a denormal operand", "add.s $f0, $f2, $f4", {2: 0x00000001, 4: fs(1.0)}),
                     ("a NaN operand", "mul.s $f0, $f2, $f4", {2: 0x7F800001, 4: fs(1.0)}),
                     ("a quiet NaN to neg", "neg.s $f0, $f2", {2: 0x7FBFFFFF}),
                     ("divide by zero", "div.s $f0, $f2, $f4", {2: fs(1.0), 4: 0}),
                     ("0/0 (invalid)", "div.s $f0, $f2, $f4", {2: 0, 4: 0}),
                     ("an underflow", "mul.s $f0, $f2, $f2", {2: fs(1e-30)}),
                     ("cvt.w out of range", "cvt.w.s $f0, $f2", {2: fs(3e9)}),
                     ("cvt.s.s (no such operation)", ".word 0x46001020", {2: fs(1.0)})):
    f = dict(f)
    f[0] = 0xDEADBEEF
    m, excs = fpu(src + "\n", f=f)
    check(name + ": UnImp", lib.shim_fcr31(m.t) & UNIMP, UNIMP)
    check(name + ": destination kept", lib.shim_fpr(m.t, 0), 0xDEADBEEF)
    check(name + ": the interrupt line", lib.shim_fpu_line(m.t), 1)
    check(name + ": (interrupts off: no exception)", excs, [-1])
# ... taken at once when enabled: EPC at the instruction
m, excs = fpu("nop\n add.s $f0, $f2, $f4\n", status=CU1 | IEC | 0x400, f={2: 0x00000001, 4: 0})
check("FPU interrupt: Int at the instruction", excs, [-1, INT])
check("FPU interrupt: EPC the FP instruction", m.epc, KSEG1 | CODE + 4)
check("FPU interrupt: Cause.IP2", (m.cause >> 10) & 1, 1)
# an enabled inexact traps: no result, Cause I, no flag
m, excs = fpu("div.s $f0, $f2, $f4\n", fcr31=X_I << 7, f={0: 0xDEADBEEF, 2: fs(1.0), 4: fs(3.0)})
check("inexact enabled: no result", lib.shim_fpr(m.t, 0), 0xDEADBEEF)
check("inexact enabled: Cause I, flags untouched", lib.shim_fcr31(m.t), X_I << 7 | X_I << 12)
check("inexact enabled: the line", lib.shim_fpu_line(m.t), 1)
m, excs = fpu("ctc1 $zero, $31\n nop\n", status=CU1 | IEC | 0x400, fcr31=X_I << 7 | X_I << 12, steps=1)
check("ctc1 clearing Cause: the line drops", lib.shim_fpu_line(m.t), 0)
m, excs = fpu("ctc1 $a0, $31\n nop\n nop\n", status=CU1 | IEC | 0x400, regs=dict(a0=X_Z << 7 | X_Z << 12), steps=2)
check("ctc1 writing an enabled Cause: Int after it", excs, [-1, INT])
check("ctc1 writing an enabled Cause: EPC the next instruction", m.epc, KSEG1 | CODE + 4)
# LWC1/SWC1: a double from big-endian memory, high word first
m = M(fpu=True, status=CU1)
m.set_word(DATA, 0x400921FB)
m.set_word(DATA + 4, 0x54442D18)
m.start("lwc1 $f1, 0($a0)\n lwc1 $f0, 4($a0)\n swc1 $f0, 8($a0)\n swc1 $f1, 12($a0)\n", a0=KSEG1 | DATA)
m.step(4)
check("lwc1 pair: pi", dget(m, 0), fd(3.141592653589793))
check("swc1 pair", (m.word(DATA + 8), m.word(DATA + 12)), (0x54442D18, 0x400921FB))
exc_case("lwc1 misaligned", "lwc1 $f0, 2($a0)\n", ADEL, status=CU1, regs=dict(a0=KSEG1 | DATA), badvaddr=KSEG1 | DATA + 2,
         m=M(fpu=True, status=CU1))
# the FPU's latency: mul.d then a dependent store waits
m = M(fpu=True, status=CU1).start("mul.d $f0, $f2, $f4\n swc1 $f0, 0($a0)\n", a0=KSEG1 | DATA)
c0 = m.clk
m.step(2)
check("mul.d then swc1: 1 + 4 + 1 clocks", m.clk - c0, 6)

# ---- The wait-loop skip (mips_wait.c) ----
# IRIX 5.3's idle loop (its kernel at 80015A94): two flags polled, a load's
# delay filled with a nop. With the skip a slice passes without the CPU:
# the clock at the slice's end, the CPU at the loop's start with the
# registers a pass leaves; without it the same loop spins
IDLE = """loop: lw $t0, 0($s1)
 nop
 beq $t0, $zero, second
 nop
 break
 nop
second: lw $t3, 0($s0)
 nop
 bne $t3, $zero, loop
 nop
 break
"""
def idle_machine(skip, entry=CODE, **regs):
    m = M()
    m.set_word(DATA, 0)                         # (the first flag: nothing to do)
    m.set_word(DATA + 4, 1)                     # (the second: go on waiting)
    m.load(assemble(IDLE), CODE)
    lib.shim_set_pc(m.t, KSEG1 | entry)
    m.r("s1", KSEG1 | DATA)
    m.r("s0", KSEG1 | DATA + 4)
    for k, v in regs.items():
        m.r(k, v)
    lib.shim_set_wait_skip(m.t, 1 if skip else 0)
    return m
for entry, t0, what in ((CODE, 0, "from its start"), (CODE + 24, 0x1234, "entered at its second load, t0 stale")):
    m = idle_machine(True, entry, t0=t0, t3=0x5678)
    c0 = m.clk
    lib.shim_run(m.t, 100000)
    check("idle loop %s: skipped" % what, lib.shim_wait_skips(m.t), 1)
    check("idle loop %s: the clock at the slice's end" % what, m.clk - c0, 100000)
    check("idle loop %s: few instructions run" % what, lib.shim_insns(m.t) < 200, True)
    check("idle loop %s: at its start" % what, m.pc, KSEG1 | CODE)
    check("idle loop %s: t0, t3 as a pass leaves them" % what, (m.r("t0"), m.r("t3")), (0, 1))
    n = idle_machine(False, entry, t0=t0, t3=0x5678)
    lib.shim_run(n.t, 100000)
    check("idle loop %s without the skip: the same registers" % what, (n.r("t0"), n.r("t3")), (0, 1))
    check("idle loop %s without the skip: no skip" % what, lib.shim_wait_skips(n.t), 0)
# a check inside a pass: the CPU set to the state a pass leaves at the loop's
# start (t2 is 0 there and 1 or 2 everywhere else), from six phases
PHASES = "loop: ori $t2, $zero, 1\n ori $t2, $zero, 2\n lw $t0, 0($s1)\n nop\n beq $t0, $zero, loop\n ori $t2, $zero, 0\n break\n"
got = []
for phase in range(6):
    m = M()
    m.set_word(DATA, 0)
    m.start(PHASES, s1=KSEG1 | DATA, t2=0)
    lib.shim_set_wait_skip(m.t, 1)
    m.step(phase)
    lib.shim_run(m.t, 100000)
    got.append((lib.shim_wait_skips(m.t), m.pc, m.r("t2")))
check("a check inside a pass: skipped at the loop's start, t2 as there", got, [(1, KSEG1 | CODE, 0)] * 6)
# the words the check reads are the CPU's: through kseg0 the I-cache's, even
# where memory has changed under it (a store in place of the loop's nop:
# what the CPU doesn't run, the check mustn't read)
m = M(icache=4, dcache=4)
m.set_word(DATA, 0)
m.set_word(DATA + 4, 1)
m.load(assemble(IDLE), CODE)
lib.shim_set_pc(m.t, KSEG0 | CODE)
m.r("s1", KSEG1 | DATA)
m.r("s0", KSEG1 | DATA + 4)
lib.shim_set_wait_skip(m.t, 1)
lib.shim_run(m.t, 100000)
m.set_word(CODE + 4, 0xAE200008)                # (sw $zero, 8($s1), in memory only)
m.set_word(DATA + 8, 0x55)
lib.shim_run(m.t, 100000)
check("idle loop in kseg0, memory changed under the I-cache: skipped by the cached words",
      (lib.shim_wait_skips(m.t), m.pc, m.word(DATA + 8)), (2, KSEG0 | CODE, 0x55))
# and through kseg1 the same code is memory's, the I-cache's words aside:
# the store runs, nothing to skip
lib.shim_set_pc(m.t, KSEG1 | CODE)
lib.shim_run(m.t, 100000)
check("the same loop through kseg1: memory's words (it stores), not skipped",
      (lib.shim_wait_skips(m.t), m.word(DATA + 8)), (2, 0))
# a loop across a page's end, its two pages mapped apart: each page's own
# physical address (the page after the first one's holds BREAKs; above 64
# KB: an address's offset in the bus's RAM unit, all of it)
for skip in (True, False):
    m = M()
    m.set_word(DATA, 0)
    m.set_word(DATA + 4, 1)
    code = assemble(IDLE)
    m.load(code[:24], 0x35FE8)
    m.load(code[24:], 0x49000)
    m.load(assemble("break\n" * 16), 0x36000)
    lib.shim_set_tlb(m.t, 3, 0x00400000, 0x35000 | 0x200 | 0x100)
    lib.shim_set_tlb(m.t, 4, 0x00401000, 0x49000 | 0x200 | 0x100)
    lib.shim_set_pc(m.t, 0x00400FE8)
    m.r("s1", KSEG1 | DATA)
    m.r("s0", KSEG1 | DATA + 4)
    lib.shim_set_wait_skip(m.t, 1 if skip else 0)
    lib.shim_run(m.t, 100000)
    check("idle loop across two pages mapped apart%s" % ("" if skip else ", without the skip"),
          (lib.shim_wait_skips(m.t), m.pc, m.r("t0"), m.r("t3")), (1 if skip else 0, 0x00400FE8, 0, 1))
# in the PROM (not the bus's RAM: read through its peek)
m = M()
m.set_word(DATA, 0)
m.set_word(DATA + 4, 1)
m.load(assemble(IDLE), ROM + 0x100)
lib.shim_set_pc(m.t, KSEG1 | ROM + 0x100)
m.r("s1", KSEG1 | DATA)
m.r("s0", KSEG1 | DATA + 4)
lib.shim_set_wait_skip(m.t, 1)
lib.shim_run(m.t, 100000)
check("idle loop in the PROM: skipped", (lib.shim_wait_skips(m.t), m.pc), (1, KSEG1 | ROM + 0x100))
# the loop's way out: the first flag set (between slices, as a device or an
# interrupt handler would) takes the CPU out at the next slice
m = idle_machine(True)
lib.shim_run(m.t, 100000)
m.set_word(DATA, 1)
lib.shim_run(m.t, 1000)
check("idle loop: a flag set between slices ends it (BREAK)", m.cp0(13) >> 2 & 31, BP)
# an interrupt due: not skipped, taken
m = idle_machine(True)
lib.shim_set_status_raw(m.t, IEC | 0x400)
lib.shim_run(m.t, 1000)
lib.shim_set_irq(m.t, 1)
lib.shim_run(m.t, 1000)
check("idle loop: an interrupt due is taken", (m.cp0(13) >> 2 & 31, lib.shim_wait_skips(m.t)), (INT, 1))
# what isn't a wait: a loop that counts down (run to its end, every
# instruction), one that stores, one that reads a load's register in its
# delay slot (the pipeline's old value: the interpreter's answer)
for name, src, regs, want in (
        ("a counting loop", "loop: addiu $a0, $a0, -1\n bne $a0, $zero, loop\n nop\n break\n", dict(a0=3000), None),
        ("a loop that stores", "loop: sw $zero, 0($a1)\n lw $t0, 0($a2)\n nop\n beq $t0, $zero, loop\n nop\n break\n",
         dict(a1=KSEG1 | DATA + 8, a2=KSEG1 | DATA), None),
        ("a load read in its delay slot", "loop: lw $t0, 0($a2)\n addu $t1, $t0, $zero\n beq $t3, $zero, loop\n nop\n"
         " break\n", dict(a2=KSEG1 | DATA + 4, t0=7, t3=0), None)):
    runs = []
    for skip in (True, False):
        m = M()
        m.set_word(DATA, 0)
        m.set_word(DATA + 4, 1)
        m.start(src, **regs)
        lib.shim_set_wait_skip(m.t, 1 if skip else 0)
        lib.shim_run(m.t, 20000)
        runs.append((m.pc, m.clk, lib.shim_insns(m.t), [m.r(k) for k in range(32)], lib.shim_wait_skips(m.t)))
    check(name + ": not skipped", runs[0][4], 0)
    check(name + ": the interpreter's PC, clock, instructions and registers", runs[0][:4], runs[1][:4])

# ---- The disassembler's text where LLVM can't check it (roundtrip.py) ----
for word, pc, want in ((0x42000010, 0, "rfe"), (0x4100FFFF, 0x1000, "bc0f 0x1000"), (0x41010001, 0x1000, "bc0t 0x1008"),
                       (0x49010002, 0, "bc2t 0xc"), (0x40486000, 0, "cfc0 $t0, $12"), (0x4AABCDEF, 0, "cop2 0xabcdef"),
                       (0xC0A40010, 0, "lwc0 $4, 16($a1)"), (0x4C032000, 0, "mfc3 $v1, $4"),
                       (0x00000000, 0, "nop"), (0x0411FFFF, 0x80000000, "bgezal $zero, 0x80000000"),
                       (0x0C000000, 0xBFC00000, "jal 0xb0000000"), (0x00E0F809, 0, "jalr $ra, $a3"),
                       (0x7C000000, 0, ".word 0x7c000000"), (0x46001020, 0, "cop1 0x1020"),
                       (0x46200825, 0, "cop1 0x200825")):
    check("disasm %08x" % word, lib.shim_disasm(word, pc).decode(), want)

print("%d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
