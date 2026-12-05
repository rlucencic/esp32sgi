"""The disassembler, by round trip: its text assembled by LLVM gives back the word.

    roundtrip.py --lib build/libmipsshim.so [--llvm DIR] [--cases N] [--seed S]

Random words of every MIPS I instruction (the integer ones, CP0's, the
R3010's, coprocessors 2 and 3's moves, loads and stores), the fields an
encoding ignores cleared (an assembler can't give them back). Two
mechanical changes before assembling: a branch's target address back to
the byte offset LLVM's MIPS assembler takes for a number (target - pc - 4:
it checks the disassembler's target arithmetic, sign and shift included);
and the instructions LLVM 18 doesn't know (rfe, bc0f/bc0t, bc2/bc3,
cfc0/ctc0/cfc2/ctc2/cfc3/ctc3, mfc3/mtc3, lwc0/swc0, copN operations) as
.word of the original, counted (--show-unknown lists them; programs.py
checks their text in fixed cases).
"""
import argparse
import ctypes
import os
import random
import re
import subprocess
import sys
import tempfile

p = argparse.ArgumentParser()
p.add_argument("--lib", required=True)
p.add_argument("--llvm", default="/usr/lib/llvm-18/bin")
p.add_argument("--cases", type=int, default=20000)
p.add_argument("--seed", type=int, default=1)
p.add_argument("--show-unknown", action="store_true")
a = p.parse_args()
rng = random.Random(a.seed)
lib = ctypes.CDLL(a.lib)
lib.shim_disasm.restype = ctypes.c_char_p
lib.shim_disasm.argtypes = [ctypes.c_uint32, ctypes.c_uint32]


def bits(n):
    return rng.getrandbits(n)


def r():
    return rng.randrange(32)


def even():
    return rng.randrange(16) * 2


def special(fn, rs=0, rt=0, rd=0, sa=0):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn


def itype(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF)


def cop1(fmt, fn, ft, fs, fd):
    return 0x11 << 26 | fmt << 21 | ft << 16 | fs << 11 | fd << 6 | fn


def gen():
    k = rng.randrange(14)
    if k == 0:
        fn = rng.choice([0, 2, 3])
        return special(fn, rt=r(), rd=r(), sa=r())
    if k == 1:
        fn = rng.choice([4, 6, 7, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B])
        return special(fn, rs=r(), rt=r(), rd=r())
    if k == 2:
        c = rng.randrange(8)
        if c == 0:
            return special(8, rs=r())
        if c == 1:
            return special(9, rs=r(), rd=r())
        if c == 2:
            return special(0x0C) | bits(20) << 6
        if c == 3:
            return special(0x0D) | bits(20) << 6
        if c == 4:
            return special(rng.choice([0x10, 0x12]), rd=r())
        if c == 5:
            return special(rng.choice([0x11, 0x13]), rs=r())
        return special(rng.choice([0x18, 0x19, 0x1A, 0x1B]), rs=r(), rt=r())
    if k == 3:
        return itype(1, r(), rng.choice([0, 1, 16, 17]), bits(16))
    if k == 4:
        return rng.choice([2, 3]) << 26 | bits(26)
    if k == 5:
        op = rng.choice([4, 5, 6, 7])
        return itype(op, r(), r() if op < 6 else 0, bits(16))
    if k == 6:
        op = rng.choice([8, 9, 10, 11, 12, 13, 14, 15])
        return itype(op, r() if op != 15 else 0, r(), bits(16))
    if k == 7:
        op = rng.choice([0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x28, 0x29, 0x2A, 0x2B, 0x2E])
        return itype(op, r(), r(), bits(16))
    if k == 8:                                      # COP0
        c = rng.randrange(4)
        if c == 0:
            return 0x10 << 26 | rng.choice([0, 4]) << 21 | r() << 16 | r() << 11
        if c == 1:
            return 0x42000000 | rng.choice([1, 2, 6, 8, 0x10])
        if c == 2:
            return 0x10 << 26 | 8 << 21 | rng.randrange(2) << 16 | bits(16)
        return 0x10 << 26 | rng.choice([2, 6]) << 21 | r() << 16 | r() << 11
    if k == 9:                                      # COP1 moves and branches
        c = rng.randrange(3)
        if c == 0:
            return 0x11 << 26 | rng.choice([0, 2, 4, 6]) << 21 | r() << 16 | r() << 11
        return 0x11 << 26 | 8 << 21 | rng.randrange(2) << 16 | bits(16)
    if k == 10:                                     # COP1 operations
        fmt = rng.choice([0x10, 0x11, 0x14])
        d = fmt == 0x11
        reg = even if d else r
        if fmt == 0x14:
            fn = rng.choice([0x20, 0x21])
            return cop1(fmt, fn, 0, r(), even() if fn == 0x21 else r())
        c = rng.randrange(4)
        if c == 0:
            return cop1(fmt, rng.randrange(4), reg(), reg(), reg())
        if c == 1:
            return cop1(fmt, rng.choice([5, 6, 7]), 0, reg(), reg())
        if c == 2:
            fn = rng.choice([x for x in (0x20, 0x21, 0x24) if x != (0x20 if not d else 0x21)])
            return cop1(fmt, fn, 0, reg(), even() if fn == 0x21 else r())
        return cop1(fmt, 0x30 | rng.randrange(16), reg(), reg(), 0)
    if k == 11:                                     # COP2, COP3
        z = rng.choice([2, 3])
        c = rng.randrange(3)
        if c == 0:
            return (0x10 | z) << 26 | rng.choice([0, 2, 4, 6]) << 21 | r() << 16 | r() << 11
        if c == 1:
            return (0x10 | z) << 26 | 8 << 21 | rng.randrange(2) << 16 | bits(16)
        return (0x10 | z) << 26 | 1 << 25 | bits(25)
    # LWCz/SWCz
    return itype(rng.choice([0x30, 0x31, 0x32, 0x33, 0x38, 0x39, 0x3A, 0x3B]), r(), r(), bits(16))


UNKNOWN = re.compile(r"^(rfe|bc[023][ft]|[cm][ft]c3|[cm]tc0x|cfc0|ctc0|cfc2|ctc2|lwc0|swc0|cop[0-3])\b")
BRANCH = re.compile(r"^(beq|bne|blez|bgtz|bltz|bgez|bltzal|bgezal|bc1f|bc1t) (.*)0x([0-9a-f]+)$")

words = [gen() for _ in range(a.cases)]
texts = [lib.shim_disasm(w, 4 * k).decode() for k, w in enumerate(words)]
lines = []
unknown = 0
seen_unknown = set()
for k, (w, t) in enumerate(zip(words, texts)):
    if UNKNOWN.match(t) or t.startswith(".word"):
        unknown += 1
        seen_unknown.add(t.split()[0])
        lines.append(".word 0x%08x" % w)
        continue
    mt = BRANCH.match(t)
    if mt:
        off = (int(mt.group(3), 16) - (4 * k + 4)) & 0xFFFFFFFF
        if off & 0x80000000:
            off -= 1 << 32
        t = "%s %s%d" % (mt.group(1), mt.group(2), off)
    lines.append(t)
with tempfile.TemporaryDirectory() as d:
    s, o, b = (os.path.join(d, n) for n in ("t.s", "t.o", "t.bin"))
    with open(s, "w") as f:
        f.write(".set noreorder\n.set noat\n.set nomacro\n" + "\n".join(lines) + "\n")
    res = subprocess.run([os.path.join(a.llvm, "llvm-mc"), "-triple=mips", "-mcpu=mips1", "-filetype=obj", s,
                          "-o", o], capture_output=True, text=True)
    if res.returncode:
        print(res.stderr[:3000])
        sys.exit(1)
    subprocess.run([os.path.join(a.llvm, "llvm-objcopy"), "-O", "binary", "-j", ".text", o, b], check=True)
    out = open(b, "rb").read()
fails = 0
for k, w in enumerate(words):
    back = int.from_bytes(out[4 * k:4 * k + 4], "big")
    if w != back:
        fails += 1
        if fails <= 20:
            print("%08x -> %-40s -> %08x" % (w, texts[k], back))
print("%d words, %d LLVM can't assemble (as .word), %d different" % (len(words), unknown, fails))
if a.show_unknown:
    print("not assembled:", " ".join(sorted(seen_unknown)))
sys.exit(1 if fails else 0)
