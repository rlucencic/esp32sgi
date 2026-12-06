#!/usr/bin/env python3
"""rv.h's encodings against the GNU assembler: rv_enc_test prints each
instruction as assembler text and as rv.h's word; the text is assembled
(riscv32-esp-elf-as -march=rv32im, no compressed instructions) and the words
compared in order.

    rv_enc_check.py <rv_enc_test binary> [assembler]"""
import os
import subprocess
import sys
import tempfile

test = sys.argv[1]
asm = sys.argv[2] if len(sys.argv) > 2 else "riscv32-esp-elf-as"
objcopy = asm[:-2] + "objcopy"
lines = [l.split("\t", 1) for l in subprocess.run([test], capture_output=True, text=True, check=True)
         .stdout.splitlines()]
with tempfile.TemporaryDirectory() as d:
    s, o, b = (os.path.join(d, n) for n in ("t.s", "t.o", "t.bin"))
    with open(s, "w") as f:
        f.write(".option norvc\n.text\n")
        for k, (_, text) in enumerate(lines):
            # a branch's ".+n" from its own address: each instruction at a
            # label of its own
            f.write("i%d: %s\n" % (k, text.replace(",.", ",i%d" % k)))
    subprocess.run([asm, "-march=rv32im", s, "-o", o], check=True)
    subprocess.run([objcopy, "-O", "binary", "-j", ".text", o, b], check=True)
    data = open(b, "rb").read()
bad = 0
for k, (word, text) in enumerate(lines):
    got = int.from_bytes(data[4 * k:4 * k + 4], "little")
    if got != int(word, 16):
        bad += 1
        if bad <= 20:
            print("differs: %s  rv.h %s, as %08x" % (text, word, got))
print("%d instructions, %d different" % (len(lines), bad))
sys.exit(1 if bad else 0)
