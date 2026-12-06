# A translating core for the R3000: the design, 2026-12-06

Phase 7's speed work (`docs/plan.md`, Risks: "a translating core might").
The interpreter (`components/mips/mips.c`) runs IRIX on the Tab5 at 3-7%
of real time: 1.8 million instructions a second on the P4's 360 MHz,
~200 clocks an instruction.

## Where the interpreter's time goes (measured 2026-12-06)

The console's profiler on the Tab5, IRIX at the demos desktop with
buttonfly (40000 samples of core 1, the build of b319c59):

| function | share |
|---|---|
| `mips_step` (the fetch inlined) | 79.3% |
| `load` | 9.9% |
| `mips_run` | 5.7% |
| `tlb_translate` | 4.2% |
| the bus callbacks, `refill`, `store` | under 0.5% |

By instruction (the samples' PCs against the disassembly) no line
stands out: about 0.5% a P4 instruction along the whole common path:
the hook test, the 64-bit `clk++` and `insns++`, the fetch (segment test,
the I-cache's tag and data), the interrupt test (`mips_ip_lines()`), the
decode into rs/rt and their registers, the switch, the load delay's
bookkeeping at the end. About 120 P4 instructions an instruction, each
about a clock: the interpreter's shape, not a slow spot. A real-time
33 MHz R3000 needs ~15 P4 clocks an instruction; translated code can come
near that, a C interpreter can't.

## What the instructions are: mostly IRIX's idle loop

`sgi_host`'s `SGI_OPSTAT` (each opcode's share, the PC's segments, the
hottest PCs) over IRIX's boot (0-140 s of machine time, the LG1 disk,
16 MB) and over the demos desktop after the login (170-260 s):

| | boot | desktop |
|---|---|---|
| `sll zero,zero,0` (nop) | 49.4% | 49.8% |
| LW | 22.4% | 25.0% |
| BEQ | 11.0% | 12.5% |
| BNE | 11.0% | 12.4% |
| user mode | 6.0% | 0.0% |

About 94% of the boot's instructions and all of the quiet desktop's were
one loop, the kernel's idle loop at 80015A94 (interrupts on):

```
80015A94  lw   t0, -31652(gp)      a kernel variable
80015A98  nop
80015A9C  beq  t0, zero, 80015AC0
80015AAC  ...                      (t0 set: something to run)
80015AC0  lw   t3, 0(s0)           s0 FFFFA09C: kseg2, the PDA
80015AC4  nop
80015AC8  bne  t3, zero, 80015A94
80015ACC  nop
```

On the Tab5 the 3-7% was mostly this loop running until IRIX's next
clock tick: the boot's 140 s of machine time are mostly waiting. So the
first stage is a skip, not translation.

## Stage 0: the wait-loop skip (2026-12-06)

`components/mips/mips_wait.c` (esp32ami's `wait.c` the model): every 64
instructions `mips_run()` checks; while the PC stays near the last
check's, the loop around it is found (a branch back to at or before the
PC within 32 instructions) and kept with its words. A pass is worked out
from the registers and memory as they are, without side effects (D-cache
hits, or plain memory uncached, through the bus's new `peek`): ALU
instructions, loads, branches inside the loop. If it comes back to the
loop's start with the registers it started with (or one pass later: the
CPU is then set to that pass's state at the start), it would spin the
same until an interrupt or a device's write to memory, which come between
`mips_run()`'s slices: the clock goes to the slice's end.

- **A check every 64 instructions met the same place in the 8-instruction
  loop every time**: half its places are a delay slot or a load's slot,
  where a check can't start (the first version: 18% of the machine time
  skipped). Such a check now asks again at the next instruction: 80%.
- Host, the boot, the login at 150 s and the desktop to 260 s: 864 M
  instructions instead of 7765 M, 19 s on the PC instead of ~3 min
  without the trace hook; the same pictures (the desktop at 160 s,
  buttonfly and the Notifier at 240 s). `SGI_NOWAIT=1` turns it off.
- `programs.py`'s cases: IRIX's loop shape (from its start, entered at its
  second load with a stale register, a flag set between slices ends it,
  an interrupt due is taken), a check inside a pass from six phases, and
  three loops that aren't waits (one counting, one storing, one reading a
  load's register in its delay slot) giving the interpreter's PC, clock,
  instruction count and registers. Four planted bugs, each caught: no
  load-delay rule, no fixed-point test, the registers not set from the
  pass, stores taken as nops.

What the rest is (the same run, 864 M instructions): 43% user mode, 55%
the kernel, 2% the PROM; loads 20%, stores 13%; straight runs between
branches 2.6 instructions on average. Two counting delay loops (the
kernel's `bgez v1 / subu v1,v1,v0` at 80002B14 and one at 8071197C) ~8%;
nothing else stands out. That is the translator's. (The delay loops could
be skipped too: a loop that only adds constants and compares comes back
each pass with its registers moved by fixed amounts, so the passes left
before a comparison flips can be worked out. Not done yet: ~8%.)

## What the P4 allows

From esp32ami's translator (`../esp32ami/docs/jit-design-2026-11-27.md`):
code in PSRAM runs once `CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION`
is off (esp32sgi had it on), written through the data cache and synced
with `esp_cache_msync()` (C2M data, then M2C instructions, aligned to the
cache line); straight code warm at ~1.8 clocks an instruction. No Zbb
(`-march=rv32imafc_zicsr_zifencei_xesppie`): no `rev8`, so a big-endian
word from memory costs a swap.

## The rule

Not the interpreter's every clock, as esp32ami's translator is: an
R3000's instruction fetch goes through a 32 KB I-cache with a tag per
word, and checking a tag for each instruction run would cost what the
translation saves. So:

- **The machine's state** (the registers, HI/LO, CP0, memory, the
  D-cache's tags and data, every exception with its EPC, BD, BadVAddr,
  Context, EntryHi) is the interpreter's at every instruction where it
  can be seen: an exception, a block's exit, a call into the machine (a
  device register, a cache miss's refill).
- **Clocks**: the interpreter's with every cached instruction fetch a
  hit. An uncached fetch (the PROM from kseg1) costs what the machine's
  fetch callback would add, worked out once when the block is made. Data
  accesses as the interpreter has them (the D-cache's hits and refills,
  uncached accesses' waits through the callbacks), MULT/DIV's interlock
  the same. The I-cache's tags aren't filled by translated code.
- **Interrupts and the slice's end** between blocks only (a block is a
  few instructions; the interpreter looks before each instruction).
- **Code that changes**: a store or a DMA into a page with translated
  code drops the page's blocks; a new memory map drops them all. Stale
  instructions from the I-cache (what a real R3000 runs until software
  flushes) aren't reproduced: correct software flushes.
- **The caches isolated or swapped** (SR's IsC or SwC: the PROM's cache
  tests, IRIX's flushes): the interpreter alone.

The interpreter stays the reference; the host checks the translated code
against it (random instruction sequences, below) and the PROM and IRIX
against the interpreter's runs.

## The parts

- `components/mips/mips_jit.c`: the block cache (VA and PA to a block: a
  block holds branch targets worked out from its VA, so a user process's
  page at the same VA in another process is another block), the physical
  pages holding translated code, the dispatcher (`mips_run()` when the
  translator is on), the invalidation, the heat counts.
- `components/mips/mips_jit_rv.c`: MIPS into RISC-V, the shared routines
  at the arena's start (the prologue, the exit, the calls into C).
- `components/mips/rv.h`: esp32ami's RV32IM encoder (copied: the MIPS core
  is this project's, MIT like esp32ami); its encodings checked against the
  GNU assembler (`test/rv_enc_test.c`).
- `components/mips/test/rvsim.c`: esp32ami's RV32IM interpreter: the host
  runs the code the board runs. The host builds that use it link
  non-position-independent with the heap low (every address 32 bits).
  sdlsgi keeps the interpreter (a desktop runs it at full speed; RISC-V
  through rvsim would be slower).

## Blocks

- From a PC reached by a jump (a branch's target, the instruction after a
  not-taken branch, an exception vector, the instruction after one the
  interpreter ran) through the next branch or jump and its delay slot, at
  most 32 instructions, never across a 4 KB page (a branch in a page's last
  word ends the block before it).
- An instruction the translator doesn't know ends the block before it;
  the interpreter runs it. In a delay slot: the block ends before the
  branch.
- The load delay worked out when translating: a load whose next
  instruction doesn't read its register writes at once (what compilers
  emit: they fill the slot with something else). One whose next
  instruction reads it ends the block before the load (the interpreter
  runs the pair). A load in a branch's delay slot leaves its value in
  flight (`ld_reg`, `ld_val`) at the block's exit: the dispatcher commits
  it before the next block when that block's first instruction doesn't
  read the register (each block records what its first instruction
  reads), else the interpreter runs that instruction.
- Registers in `mips_t` (s0 points at it); no register kept in a P4
  register across instructions in the first version.
- Every load and store through C first (the interpreter's `load()` and
  `store()`: the segments, the TLB, the D-cache, the bus), with the
  instruction's PC and delay slot passed for the exception; then inline
  paths for the common cases, measured.

## Time

- `m->clk` (64 bits) brought up to date at each block's exit and before
  each call into C: the instructions since the last update, the uncached
  fetches' waits, added as constants.
- The slice's end: `clk - until` as a signed 32-bit difference, so
  `mips_end_run()` sets `until` to `clk` (it set 0).
- MULT/DIV: `hilo_ready` as the interpreter sets it; MFHI/MFLO compare
  with the clock as it is (a constant when MULT and MFHI share a block with
  no memory access between them).

## Stages

1. The machinery and the integer instructions (ALU, shifts, LUI,
   branches and jumps with their slots, MULT/DIV and HI/LO, loads and
   stores through C), on the host through rvsim: random sequences against
   the interpreter, the PROM to its menu, IRIX to the desktop.
2. The Tab5: the arena, the caches' sync, speed against the interpreter.
3. Blocks reaching each other directly; inline loads and stores (a
   direct-mapped table of the TLB's recent pages, the D-cache's tag), CP0's
   moves and the TLB refill handler, the FPU through C.
