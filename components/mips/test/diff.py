"""The integer unit against another implementation, one random instruction at a time.

    diff.py --lib build/libmipsshim.so [--cases N] [--seed S]

The other is Unicorn's MIPS (QEMU's, a MIPS32 24Kf, big-endian), used only
as a test oracle, for what MIPS I shares with MIPS32: the ALU and its
overflow traps, shifts, LUI, MULT/MULTU/DIV/DIVU (no division by zero:
MIPS32 leaves it unpredictable; programs.py has the R3000A's), the HI/LO
moves, loads and stores of every size to 0x0000-0x0FFF (LWL/LWR/SWL/SWR
at every offset, the misaligned ones' address errors), every branch and
jump with its link, SYSCALL and BREAK. Each case: random registers, HI,
LO and data; one random instruction at 0x2000 and a NOP after it (a
branch's delay slot, and no load-delay hazard: Unicorn interlocks, the
R3000 doesn't); both run two instructions; then the registers, HI, LO,
PC and the data compared, or that both took an exception. Our core runs
in kernel mode at the same virtual addresses (kuseg mapped one to one by
wired TLB entries); CP0, the load delay and exceptions' details are
programs.py's.
"""
import argparse
import ctypes
import random
import sys

from unicorn import Uc, UcError, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_BIG_ENDIAN
from unicorn import mips_const as MC

CODE = 0x2000
DATA_SIZE = 0x1000

p = argparse.ArgumentParser()
p.add_argument("--lib", required=True)
p.add_argument("--cases", type=int, default=20000)
p.add_argument("--seed", type=int, default=1)
p.add_argument("--fpu-cases", type=int, default=5000)
p.add_argument("--show", type=int, default=10, help="mismatches to print")
a = p.parse_args()
rng = random.Random(a.seed)

lib = ctypes.CDLL(a.lib)
V, U32, I = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int
for name, res, args in (
        ("shim_new", V, [I, I, I, I, I]),
        ("shim_set_reg", None, [V, I, U32]),
        ("shim_get_reg", U32, [V, I]),
        ("shim_set_hilo", None, [V, U32, U32]),
        ("shim_get_hi", U32, [V]),
        ("shim_get_lo", U32, [V]),
        ("shim_set_pc", None, [V, U32]),
        ("shim_get_pc", U32, [V]),
        ("shim_set_tlb", None, [V, I, U32, U32]),
        ("shim_set_status_raw", None, [V, U32]),
        ("shim_step", I, [V]),
        ("shim_ram", ctypes.POINTER(ctypes.c_uint8), [V]),
        ("shim_mem_write", None, [V, U32, ctypes.c_char_p, U32]),
        ("shim_mem_read", None, [V, U32, ctypes.c_void_p, U32]),
        ("shim_disasm", ctypes.c_char_p, [U32, U32])):
    f = getattr(lib, name)
    f.restype = res
    f.argtypes = args

ours = lib.shim_new(0, 0, 1, 1, 0)
lib.shim_set_status_raw(ours, 0)
for e in range(8):                     # kuseg 0-32 KB onto physical 0-32 KB: global, valid, dirty, uncached
    lib.shim_set_tlb(ours, e, e << 12, e << 12 | 0xF00)
def shim_mem(t, pa, n):
    """the shim's RAM's bytes in the MIPS's order (the RAM itself is host-order words)"""
    buf = ctypes.create_string_buffer(n)
    lib.shim_mem_read(t, pa, buf, n)
    return buf.raw

uc = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_BIG_ENDIAN)
uc.mem_map(0, 0x100000)
REGS = [getattr(MC, "UC_MIPS_REG_%d" % i) for i in range(32)]

ALU_R = [0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B]
SHIFT = [0x00, 0x02, 0x03, 0x04, 0x06, 0x07]
MEM = {0x20: 1, 0x21: 2, 0x22: 0, 0x23: 4, 0x24: 1, 0x25: 2, 0x26: 0,
       0x28: 1, 0x29: 2, 0x2A: 0, 0x2B: 4, 0x2E: 0}


def r32():
    k = rng.random()
    if k < 0.15:
        return rng.choice([0, 1, 2, 3, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFFE, 0x80000001, 0x7FFF, 0x8000,
                           0xFFFF8000])
    if k < 0.3:
        return rng.randrange(0, 64)
    return rng.getrandbits(32)


def target_offset():
    """A branch offset (words) whose target lies in 0x1000-0x7FFC"""
    return rng.randrange((0x1000 - CODE - 4) // 4, (0x8000 - CODE - 4) // 4) & 0xFFFF


def gen(force):
    """An instruction word; registers it needs set in force"""
    k = rng.random()
    rs, rt, rd = rng.randrange(32), rng.randrange(32), rng.randrange(32)
    if k < 0.25:
        return rs << 21 | rt << 16 | rd << 11 | rng.choice(ALU_R)
    if k < 0.35:
        fn = rng.choice(SHIFT)
        return (rs << 21 if fn >= 4 else 0) | rt << 16 | rd << 11 | (rng.randrange(32) << 6 if fn < 4 else 0) | fn
    if k < 0.55:
        op = rng.choice([8, 9, 10, 11, 12, 13, 14, 15])
        return op << 26 | (rs << 21 if op != 15 else 0) | rt << 16 | rng.getrandbits(16)
    if k < 0.62:
        fn = rng.choice([0x18, 0x19, 0x1A, 0x1B])
        if fn >= 0x1A:
            if rt == 0:
                rt = rng.randrange(1, 32)
            force[rt] = force.get(rt) or (r32() or 7)
        return rs << 21 | rt << 16 | fn
    if k < 0.66:
        fn = rng.choice([0x10, 0x11, 0x12, 0x13])
        return (rd << 11 if fn in (0x10, 0x12) else rs << 21) | fn
    if k < 0.84:
        op = rng.choice(list(MEM))
        size = MEM[op]
        if rs == 0:
            rs = rng.randrange(1, 32)
        base = rng.randrange(0x100, 0xF00)
        off = rng.randrange(-0x100, 0x100)
        if size and rng.random() < 0.9:          # mostly aligned
            base &= ~(size - 1)
            off &= ~(size - 1)
        force[rs] = base
        return op << 26 | rs << 21 | rt << 16 | (off & 0xFFFF)
    if k < 0.96:
        c = rng.randrange(6)
        if c == 0:
            return rng.choice([4, 5]) << 26 | rs << 21 | rt << 16 | target_offset()
        if c == 1:
            return rng.choice([6, 7]) << 26 | rs << 21 | target_offset()
        if c == 2:
            return 1 << 26 | rs << 21 | rng.choice([0, 1, 16, 17]) << 16 | target_offset()
        if c == 3:
            return rng.choice([2, 3]) << 26 | rng.randrange(0x1000, 0x8000) >> 2
        if rs == 0:
            rs = rng.randrange(1, 32)
        force[rs] = rng.randrange(0x1000, 0x8000) & ~3
        if c == 4:
            return rs << 21 | 8
        return rs << 21 | rd << 11 | 9
    return rng.choice([0x0C, 0x0D]) | rng.getrandbits(20) << 6


fails = 0
traps = 0
for case in range(a.cases):
    force = {}
    insn = gen(force)
    regs = [0] + [r32() for _ in range(31)]
    for r, v in force.items():
        if r:
            regs[r] = v
    hi, lo = r32(), r32()
    data = bytes(rng.getrandbits(8) for _ in range(DATA_SIZE))
    code = insn.to_bytes(4, "big") + bytes(4)
    # ours
    lib.shim_mem_write(ours, 0, data, DATA_SIZE)      # (the RAM's host-order words)
    lib.shim_mem_write(ours, CODE, code, 8)
    for r in range(1, 32):
        lib.shim_set_reg(ours, r, regs[r])
    lib.shim_set_hilo(ours, hi, lo)
    lib.shim_set_status_raw(ours, 0)
    lib.shim_set_pc(ours, CODE)
    exc = lib.shim_step(ours)
    if exc == -1:
        exc = lib.shim_step(ours)
    # Unicorn
    uc.mem_write(0, data)
    uc.mem_write(CODE, code)
    uc.ctl_remove_cache(CODE, CODE + 8)     # (its translated blocks: a new instruction each case)
    for r in range(1, 32):
        uc.reg_write(REGS[r], regs[r])
    uc.reg_write(MC.UC_MIPS_REG_HI, hi)
    uc.reg_write(MC.UC_MIPS_REG_LO, lo)
    uc.reg_write(MC.UC_MIPS_REG_PC, CODE)
    try:
        uc.emu_start(CODE, 0, count=2)
        uerr = None
    except UcError as e:
        uerr = str(e)
    diffs = []
    if exc != -1 or uerr:
        traps += 1
        if (exc != -1) != (uerr is not None):
            diffs.append("exception: ours %s, Unicorn's %s" % (exc if exc != -1 else "none", uerr))
    else:
        for r in range(32):
            o, u = lib.shim_get_reg(ours, r), uc.reg_read(REGS[r])
            if o != u:
                diffs.append("r%d %08x/%08x" % (r, o, u))
        for nm, o, u in (("hi", lib.shim_get_hi(ours), uc.reg_read(MC.UC_MIPS_REG_HI)),
                         ("lo", lib.shim_get_lo(ours), uc.reg_read(MC.UC_MIPS_REG_LO)),
                         ("pc", lib.shim_get_pc(ours), uc.reg_read(MC.UC_MIPS_REG_PC))):
            if o != u:
                diffs.append("%s %08x/%08x" % (nm, o, u))
        od = shim_mem(ours, 0, DATA_SIZE)
        ud = bytes(uc.mem_read(0, DATA_SIZE))
        if od != ud:
            at = next(i for i in range(DATA_SIZE) if od[i] != ud[i])
            diffs.append("memory at %03x %02x/%02x" % (at, od[at], ud[at]))
    if diffs:
        fails += 1
        if fails <= a.show:
            print("case %d: %08x %s: %s" % (case, insn, lib.shim_disasm(insn, CODE).decode(), "; ".join(diffs)))
print("%d cases (%d with an exception on both sides), %d different" % (a.cases, traps, fails))

# ---- The FPU: one operation between loads and stores, compared through memory ----
# Operands from 0x100 (lwc1 into $f2-$f5), the rounding mode by ctc1, the
# result stored from $f0/$f1 to 0x200 and FCR31 to 0x208. Only cases the
# R3010 computes itself: where ours sets UnImp (denormals, underflow,
# division by zero, invalid, an integer conversion out of range: the kernel
# emulator's) both differ by design and the case is skipped (counted).
fpu = lib.shim_new(0, 0, 1, 1, 1)
lib.shim_set_status_raw(fpu, 0x20000000)
for e in range(8):
    lib.shim_set_tlb(fpu, e, e << 12, e << 12 | 0xF00)
uc.reg_write(MC.UC_MIPS_REG_CP0_STATUS, uc.reg_read(MC.UC_MIPS_REG_CP0_STATUS) | 0x20000000)
PROLOGUE = [0x8C090300, 0x00000000,     # lw $t1, 0x300($zero): the FCR31 to start with (its load delay)
            0x44C9F800,                 # ctc1 $t1, $31
            0xC4020100, 0xC4030104,     # lwc1 $f2, 0x100; lwc1 $f3, 0x104
            0xC4040108, 0xC405010C,     # lwc1 $f4, 0x108; lwc1 $f5, 0x10c
            0x00000000]                 # (the FP load's delay)
EPILOGUE = [0x00000000,
            0xE4000200, 0xE4010204,     # swc1 $f0, 0x200; swc1 $f1, 0x204
            0x4448F800, 0x00000000,     # cfc1 $t0, $31; nop
            0xAC080208]                 # sw $t0, 0x208($zero)


def rfloat(d):
    """A random normal number: modest exponents mostly, extreme ones at times"""
    if d:
        e = rng.choice([rng.randrange(1023 - 40, 1023 + 40)] * 3 + [rng.randrange(1, 2047)])
        return rng.getrandbits(1) << 63 | e << 52 | rng.getrandbits(52)
    e = rng.choice([rng.randrange(127 - 20, 127 + 20)] * 3 + [rng.randrange(1, 255)])
    return rng.getrandbits(1) << 31 | e << 23 | rng.getrandbits(23)


def fgen():
    fmt = rng.choice([0x10, 0x11, 0x14])
    if fmt == 0x14:
        fn = rng.choice([0x20, 0x21])
        return 0x46000000 | fmt << 21 | 2 << 11 | fn, fmt
    fn = rng.choice([0, 1, 2, 3, 0, 1, 2, 3, 5, 6, 7, 0x20, 0x21, 0x24] + list(range(0x30, 0x40)))
    if (fn == 0x20 and fmt == 0x10) or (fn == 0x21 and fmt == 0x11):
        fn = 0x24
    ft = 4 if fn < 4 or fn >= 0x30 else 0
    fd = 0 if fn < 0x30 else 0
    return 0x46000000 | fmt << 21 | ft << 16 | 2 << 11 | fd << 6 | fn, fmt


ffails = fskipped = 0
for case in range(a.fpu_cases):
    insn, fmt = fgen()
    d = fmt == 0x11
    if fmt == 0x14:
        x = rng.getrandbits(32) if rng.random() < 0.5 else rng.randrange(-100000, 100000) & 0xFFFFFFFF
        ops = x.to_bytes(4, "big") + bytes(12)          # (the integer in $f2)
    elif d:
        x, y = rfloat(True), rfloat(True)
        # $f2 low word at 0x100, $f3 high at 0x104; $f4/$f5 likewise
        ops = (x & 0xFFFFFFFF).to_bytes(4, "big") + (x >> 32).to_bytes(4, "big") + \
              (y & 0xFFFFFFFF).to_bytes(4, "big") + (y >> 32).to_bytes(4, "big")
    else:
        x, y = rfloat(False), rfloat(False)
        ops = x.to_bytes(4, "big") + bytes(4) + y.to_bytes(4, "big") + bytes(4)
    fcr = rng.randrange(4)
    prog = b"".join(w.to_bytes(4, "big") for w in PROLOGUE + [insn] + EPILOGUE)
    image = bytearray(DATA_SIZE)
    image[0x100:0x110] = ops
    image[0x300:0x304] = fcr.to_bytes(4, "big")
    # ours
    lib.shim_mem_write(fpu, 0, bytes(image), DATA_SIZE)
    lib.shim_mem_write(fpu, CODE, prog, len(prog))
    lib.shim_set_pc(fpu, CODE)
    exc = -1
    for _ in range(len(prog) // 4):
        exc = lib.shim_step(fpu)
        if exc != -1:
            break
    ours_out = shim_mem(fpu, 0x200, 12)
    fcr_ours = int.from_bytes(ours_out[8:12], "big")
    if exc != -1 or fcr_ours & 0x20000:
        fskipped += 1
        continue
    # Unicorn
    uc.mem_write(0, bytes(image))
    uc.mem_write(CODE, prog)
    uc.ctl_remove_cache(CODE, CODE + len(prog))
    try:
        uc.emu_start(CODE, CODE + len(prog))
        uerr = None
    except UcError as e:
        uerr = str(e)
    uc_out = bytes(uc.mem_read(0x200, 12))
    fcr_uc = int.from_bytes(uc_out[8:12], "big")
    diffs = []
    if uerr:
        diffs.append("Unicorn: %s" % uerr)
    else:
        res_len = 8 if (d and insn & 63 not in (0x20, 0x24) and insn & 63 < 0x30) or (insn & 63) == 0x21 else 4
        if insn & 63 >= 0x30:
            res_len = 0
        if ours_out[:res_len] != uc_out[:res_len]:
            diffs.append("result %s/%s" % (ours_out[:res_len].hex(), uc_out[:res_len].hex()))
        if fcr_ours & 0x0083F07F != fcr_uc & 0x0083F07F:
            diffs.append("fcr31 %08x/%08x" % (fcr_ours, fcr_uc))
    if diffs:
        ffails += 1
        if ffails <= a.show:
            print("fpu case %d: %08x %s (RM %d, operands %s): %s" % (case, insn, lib.shim_disasm(insn, CODE).decode(),
                                                                    fcr, ops.hex(), "; ".join(diffs)))
print("%d FPU cases (%d left to the emulator: skipped), %d different" % (a.fpu_cases, fskipped, ffails))
sys.exit(1 if fails or ffails else 0)
