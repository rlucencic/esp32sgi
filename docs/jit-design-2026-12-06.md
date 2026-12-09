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

## Stage 1, done (2026-12-06)

`mips_jit.c` (the block cache, the dispatcher, invalidation), `mips_jit_rv.c`
(the translation), `rv.h` and `test/rvsim.c` (esp32ami's encoder and RV32IM
interpreter), mips.c's helpers (loads and stores through the interpreter's
own `load()` and `store()`), the hooks (the CPU's stores into pages with
code, `ip12.c`'s DMA through `dma_copy()`, its memory map). The integer
instructions, branches and jumps with their slots, MULT/DIV and HI/LO;
the coprocessors, SYSCALL and BREAK left to the interpreter. On in
`sgi_host` (with `SGI_FAST`; `SGI_NOJIT` off) and on the Tab5 (`J 0|1` on
the console, the status page's Translator row).

- **`test/jit_test.c`**: random programs (forward branches and jumps,
  slots of any kind, loads and stores through kseg0, kseg1, valid,
  read-only and invalid TLB pages and a device that counts its reads,
  misaligned at times, overflowing ADD/SUB, MULT/DIV, LWL/LWR, a load whose
  next instruction reads it, instructions left to the interpreter), run by
  the interpreter and, from the same state, translated at once; half on a
  CPU without an I-cache whose programs overwrite their own instructions.
  Everything compared, the clock and the D-cache included: 3000 of 3000.
  Eight planted bugs, each caught: loads written at once, the clock's
  carry, DIV by zero, no overflow check, a load committed over the next
  instruction's write, an exception's count, JAL's link, stores into code
  not dropping blocks. Two of the first runs' differences were the test's
  own (the program on the vectors' I-cache lines).
- **Lockstep on IRIX** (host, the LG1 disk, the demos login, to 200-260 s):
  the debugging tools `SGI_FETCHHIT` (the interpreter's cached fetches all
  hits, the translator's rule), `SGI_JITMAX`, `SGI_JITNOBRANCH` and
  `SGI_JITEXACT` (a block leaves wherever the interpreter would stop: the
  slice's end, an interrupt due; before a delay slot with the slot as the
  PC). One-instruction blocks against the interpreter with fetch hits:
  every picture and the final state the same. Exact mode with whole blocks
  (`SGI_NOWAIT` on both sides): 6.25 billion instructions, every picture
  from 20 to 180 s and the final state the same.
- **A difference that was timing**: the normal translated run's palette
  segment 0 (only the screen's bottom row uses it) held X's default colours
  at 240 s, the interpreter's runs an RGB ramp; runs with other block
  lengths gave other colours, and the interpreter itself gives the
  translator's with fetch hits and no skip. Interrupts taken between blocks
  move such races; the exact mode is what tells a bug from timing.
- **On the Tab5**: IRIX boots with it to xdm's login in ~9.5 min (10-11
  with the interpreter), 91.7% of the instructions in blocks, but no faster
  while busy: 3-7%, ~1 M instructions a second, as the interpreter. On the
  host it made 1.3 M translations in 260 s, the 2 MB arena emptied 177
  times: ~270 bytes a block of 4.4 instructions, the loads' and stores'
  calls and the exits most of it.
- **Where the board's time goes** (core 1 while the demos desktop starts):
  the TLB 23% (`peek_translate` for the dispatcher's PC, `tlb_search` and
  `tlb_translate` for loads and stores: a scan of 64 entries whenever the
  one-entry hint misses, in user mode all the time), the dispatcher 11.7%,
  translated code 9.8%, the interpreter 9.2% (the instructions left to it,
  cold code), loads, stores, refills and the bus ~18%, idle 8.7%,
  translating 2.5%.

Next, in that order: the TLB looked up through a small direct-mapped table
of recent pages (the interpreter gains too); blocks jumping to each other
(the dispatcher's share); loads and stores inline (that table and the
D-cache's tag); smaller blocks (shared routines for the calls and exits) and
a higher heat threshold against the arena's churn; CP0's moves and the TLB
refill handler.

## The TLB's recent lookups (2026-12-07)

The first of those steps. The two one-entry hints (the last entry a fetch
and a data access matched) gave way to a table in `mips_t` of 256 recent
lookups, direct mapped by VPN: each the VPN and ASID looked up and the
entry that matched, checked against that entry on a hit (it still maps the
VPN for the ASID). A TLB write empties the slot of the VPN it writes, so a
duplicate it makes is still found by the full compare (and shuts the TLB
down as before); EntryHi's ASID needs nothing (the slots carry theirs).
The interpreter, the side-effect-free peeks and so the translator's PC
lookup all go through it. A cache of lookups only: no state the CPU shows,
so the runs are the same.

- Host, the interpreter over the boot, the login and the desktop to 260 s:
  the same 863,665,234 instructions, final state and pictures as before, in
  16.8 s instead of 19.4 s (14%); programs.py's TLB cases, jit_test, the
  machine's tests the same; the translated run to the same desktop.
- The table sits at `mips_t`'s end: before the translator's fields it moved
  `exc_taken` beyond a 12-bit offset from s0, and `mips_jit_init()` refused
  (its check).
- The Tab5: not measured yet.
- sdlsgi on the Linux PC (the interpreter: a desktop keeps real time
  anyway, so the gain is its CPU): the LG1 disk to xdm's login, then the
  build before the wait-loop skip (b319c59) beside this one, each headless
  on its own copy of the disk, 32 MB: 32% of a core against 3% at the
  login screen, the same picture.

## Blocks linked (2026-12-07)

The dispatcher's 12% of the board's core 1 (stage 1's profile) came at
every block of ~4.5 instructions. Now an exit to a fixed PC (a block's end,
both sides of a branch, J/JAL) has a three-word slot: the first time it's
taken the dispatcher makes it a jump to the target's block (`jit_rv_link()`:
`addi s2, s2, done` and the jump), and from then on the blocks run on into
each other while the clock is before `m->chain_end`.

- **Where a link holds**: the target's block must be the one for that PC
  whenever the source runs, so only unmapped targets (kseg0, kseg1) or ones
  on the source's own page (the same mapping); not from a block that
  leaves a load in flight (the dispatcher decides that one).
- **The chain's end** (`m->chain_end`, a clock's low word compared as a
  signed difference): the dispatcher sets the slice's end, at most
  `JIT_CHAIN` (64) clocks ahead; `mips_end_run()` and the machine's
  `soon()` (now `mips_lower_until()`) lower it with `until`, and
  `mips_set_irq()` makes it now when an interrupt becomes due (inside a
  chain only a device's access can do that: CP0's moves aren't translated).
  So interrupts and slices' ends still come between blocks.
- **Counted**: s2 adds up a chain's instructions, the exit routine leaves
  them in `m->chain_insns`.
- **Dropped blocks**: each block has a four-word pre-header before its entry
  that leaves for the dispatcher at its PC; dropping a block makes its
  entry's first word a jump there (`jit_rv_kill()`), so links into it go
  back to the dispatcher. A full flush takes the links with the code.
- **The wait-loop skip in chains**: IRIX's idle loop is two blocks linked to
  each other, which the dispatcher's check every 64 instructions no longer
  saw: the host's run to 260 s took 994 M instructions instead of 860 M
  with chains of 512 clocks. A chain that comes back because its time ran
  out (its last exit already linked) now has the check at once, and chains
  run 64 clocks: 868 M.
- **jit_test** now runs the translated side in slices of 50-300 clocks (a
  slice may overrun its end by a block: 117 clocks at most seen), half the
  programs across a page boundary (a page written under links from the
  other) and a quarter with a tight loop of 2000 passes first (a chain to
  itself): 3000 of 3000. Four planted bugs caught: no chain-end check (an
  overrun of ~5800 clocks), dropped entries not patched, the chain's
  instructions not counted, a slot counting one too many. Before the
  page-crossing programs and the tight loop the first two got through.
- **IRIX in lockstep** (`SGI_JITEXACT`, chains to the slice's end there):
  6.25 billion instructions, 970,198 links, the pictures from 20 to 180 s
  and the final state the same as the interpreter's. The normal run to 260
  s: the same desktop; 42.9 M chains of 17.9 instructions instead of 169 M
  blocks of 4.5.
- The arena churns a little more (the pre-headers and slots: 232 flushes
  in 260 s instead of 177).
- The Tab5: not measured yet.

## Loads inline (2026-12-07)

LB, LBU, LH, LHU and LW go through routines at the arena's start instead of
the C helpers (LWL/LWR still call them): the site loads the address into a1
and calls its routine, a record after the call (the PC and delay slot, the
clocks pending, the instructions before) and the value back in a0.

- **The fast path**: alignment; kseg0 by arithmetic in kernel mode, kuseg
  and kseg2 through the TLB's recent lookups (now holding the EntryLo that
  matched, not the entry: a TLB write empties the slots of the entry's old
  VPN and its new one, a shutdown all of them), valid and cached; the
  D-cache's tag, then the word from its data (host order: no swap), the byte
  or halfword taken out. Anything else (a miss, kseg1, an uncached page, a
  device, an exception) calls the helper with the site's clocks added to
  `m->clk` around the call (the site's own sync adds them later), or leaves
  for the dispatcher if it took an exception (the instructions before it
  added to s2).
- **Per chain in callee-saved registers** (CP0's moves aren't translated,
  an exception leaves the chain, so they hold): the table, the D-cache's
  tags, its data's distance, its index mask, the ASID, KUc.
- **jit_test**: a quarter of the programs in user mode (kuseg code, the
  device on an uncached page), a kseg2 page (and one not mapped after it),
  a page only ASID 0's with MTC0 to EntryHi switching to 5 and back, the
  invalid page and an uncached page onto data the D-cache holds (it starts
  with the data's first 4 KB): 3000 of 3000. Seven planted bugs caught: LB
  not sign-extended, no V check, no N check, no user-mode check, no ASID in
  the lookup, the clocks not given back, an exception's instructions not
  counted. The V and user-mode checks got through until the D-cache held
  the data those pages reach (a miss fell to the helper, which was right).
- **IRIX in lockstep**: 6.25 billion instructions, the pictures from 20 to
  180 s and the final state the interpreter's. The normal run to 260 s: the
  same desktop.
- **The cost, by rvsim's counts** (the host's run to 260 s, `SGI_JITNOINLINE`
  the helpers as before): calls into C 0.300 -> 0.139 a MIPS instruction,
  RISC-V instructions run in the arena 9.25 -> 13.82 (the routines' ~20-30
  against the helper's ~80-150 in C and ~18 at its site, which rvsim
  doesn't count). Two such runs part after ~80 s: where the wait-loop skip
  looks depends on when chains break, which depends on the arena's flushes
  (232 -> 168 with smaller load sites), so the skip lands elsewhere;
  exact mode shows the instructions themselves the same.
- The Tab5: not measured yet.

## Stores inline (2026-12-07)

SB, SH and SW go through routines at the arena's start as the loads do
(SWL/SWR still call the helpers): the site loads the address into a1 and
the value into a2 and calls its routine, the record after the call as a
load's.

- **The bus's RAM** (`mips_bus_t.ram`, optional): RAM's host bytes
  (big-endian) by units of `1 << ram_shift` bytes, NULL where it isn't RAM,
  and the promise that a store there is the bytes and nothing else: no
  wait states (the R3000's write buffer) and no side effect but `ram_last`,
  a word the store's bytes are merged into (the IP12's memory bus keeps
  its last word for an empty bank's reads). The IP12 gives its 64 units of
  4 MB (`m->unit`, which `map_memory()` changes in place) and `floating`.
- **The fast path**: alignment; the address as a load's (kseg0 by
  arithmetic in kernel mode, kuseg and kseg2 through the TLB's recent
  lookups: valid, cached, and dirty for a store); a unit of the bus's RAM;
  not a page translated code came from (`code_bits`: the helper's store()
  drops its blocks); then what mips.c's store() does: the D-cache written
  through (a word always, a byte or halfword merged on a hit; its data is
  host-order words, so byte k's lane is at offset k ^ 3), RAM's bytes, the
  last word. Anything else calls the helper, as the loads' slow path does
  (shared now: `emit_slow()`, and `emit_translate()` for the address).
- **Per chain in callee-saved registers**, besides the loads': s9 the
  RAM's units, s10 `code_bits`, s11 the last word. The prologue keeps
  s0-s11 now: the loads' version set s8 without saving it (rvsim shares
  no registers with C, so only the board could see it; in 2e0840d's build
  `mips_jit_run()` reloaded s8 before using it, by its disassembly).
- **On the host** the units are 64-bit pointers: the routine reads the low
  word of each (rvsim's addresses), indexing by `sizeof(void *)`.
- **jit_test**: the test bus's RAM as 4 KB units (one data page not RAM in
  a quarter of the cases: the helper), its last word compared; RAM stores
  take no wait states there now (the bus's promise). The TLB page's base
  moved from 0x00400F00 to 0x00400F80: with offsets of +-256 no store had
  reached the read-only page after it. 3000 of 3000 (two seeds). Ten planted
  bugs caught: no D check (only after the base moved), no code-page check,
  the D-cache's byte lane, RAM's byte order, the last word not kept, its
  lane, SW's tag not written, a partial store written on a miss, no
  alignment check, a NULL unit used (a crash).
- **IRIX in lockstep**: 6.25 billion instructions, the pictures from 20 to
  180 s and the final state the interpreter's. The normal run to 260 s:
  867 M instructions, the same desktop (the pictures to 120 s the same as
  the loads' build's, later ones parting by timing as before).
- **The cost, by rvsim's counts** (the host's run to 260 s): calls into C
  0.139 -> 0.028 a MIPS instruction, RISC-V instructions run in the arena
  13.82 -> 20.01. A fast store is ~55 RISC-V instructions (the address ~20,
  the unit and code checks ~15, the cache, RAM's four bytes, the last
  word); the code-page check could go into the unit table later.
- The Tab5: not measured yet.

## Uncached stores inline (2026-12-09)

After the chime the PROM clears memory through kseg1 (0-3.5 MB, then
4-16 MB: `sw zero` four to a turn at 0x80380018, ~7 M instructions over
~0.2 s of machine time from 2.1 s); on the Tab5 that stretch ran at ~10%
of real time for ~3 s. Each of those stores went to `mips_jit_sw()`:
`emit_translate()` sent kseg1 (and the TLB's uncached pages) to the slow
path, as the loads need (an uncached read of RAM adds the IP12's wait
states, which only the bus knows). A store to the bus's RAM is the same
cached or not, but for the D-cache: the R3000 writes through and an
uncached store leaves the cache alone, so mips.c's store() only skips it.

- **The store routines** take an `uncached` label from
  `emit_translate()`: kseg1 in kernel mode (its physical address by two
  shifts) and the TLB's pages with N set go there with t1 the physical
  address; `emit_store_ram()` is emitted twice, with and without the
  D-cache's part (the unit, the code-page check, RAM's bytes, the last
  word as before). Loads are as they were.
- **The code-page check** reads `code_bits`' byte for the 32 KB first and
  only a non-zero byte goes on to its page's bit (four instructions where
  most stores land, eight before).
- **The host's counts**: the clear (2.12-2.70 s of the PROM's run with the
  LG1 disk) 4.26 M calls into C -> 0.16 M, RISC-V instructions 199 M ->
  195 M; inside the loop ~25 RISC-V instructions a MIPS instruction (four
  stores of ~40 in seven instructions). IRIX's boot to 150 s: the same
  639,537,934 instructions, pictures (30, 60, 90, 120 s, the end) and LG1
  memory as before; calls into C 19.1 M -> 13.8 M, RISC-V instructions
  12.60 G -> 12.38 G.
- **jit_test** (kseg1 data, a TLB page with N, device pages: all there
  already) 3000 of 3000; planted: the D-cache written for an uncached
  store, the TLB's N pages taken as cached, the code-page check dropped on
  the uncached side, the last word not kept, kseg2 sent to the uncached
  path, a halfword's bytes swapped, the 32 KB byte check skipped, the page
  bit dropped, the wrong page's bit: all caught; kseg1's address with bit
  29 kept only sends the stores to the helper (the same results).
- **The Tab5** (three resets each with the console's `r`, then `i` every
  0.1 s: when the PC is in 0x8038xxxx, the speaker's gaps): before, the
  clear from 2.2-2.5 s to 4.61 s after the reset (~2.4 s) and ~1,850 ms of
  gaps added during it; now from 2.3-2.4 s to 2.7-2.9 s (0.3-0.6 s, the
  polling's grain) and 74-241 ms. The chime's start unchanged (441-485 ->
  413-425 ms of gaps by the clear).

What the rest of IRIX's calls into C are (rvsim's `RVSIM_CALLS=1`, the
boot to 150 s): LW 62% (of its 8.5 M: D-cache misses 2.6 M in kseg0 and
1.2 M mapped, uncached RAM 1.8 M (the PROM's polling before the kernel),
device registers 1.4 M, the TLB's recent lookups missing 1.1 M: mostly
real TLB misses, the 805 k exceptions), LBU 11.5%, MFHI/MFLO's interlock
9.7%, SW 6.4%.

**The arena's size, measured** (the same boot to 150 s, sgi_host with
`SGI_JITARENA` and `-DJIT_BLOCKS=`; the runs differ a little by timing):

| arena, blocks at most | translations | flushes | interpreted | RISC-V | calls into C |
|---|---|---|---|---|---|
| 2 MB, 8192 (the Tab5's) | 704 k | 92 | 8.6% | 12.37 G | 13.8 M |
| 4 MB, 16384 | 356 k | 28 | 5.9% | 12.89 G | 14.3 M |
| 8 MB, 32768 | 195 k | 12 | 5.0% | 13.09 G | 14.5 M |
| 2 MB, JIT_HOT 32 | 505 k | 68 | 10.1% | 12.19 G | 13.5 M |
| 2 MB, JIT_HOT 8 | 924 k | 119 | 7.4% | 12.56 G | 14.0 M |
| 2 MB, heat kept over a flush | 1,839 k | 231 | 4.9% | 12.96 G | 14.5 M |
| 2 MB, heat halved at a flush | 914 k | 118 | 7.5% | 12.55 G | 14.0 M |

IRIX's boot runs more code than 2 MB of blocks hold: the arena fills
every ~1.6 s and everything goes. Of the interpreted instructions 90% are
code not yet hot again (49.5 M of 55 M; the IsC cache flushes 0.9 M,
untranslatable ones 1.6 M). A translation took ~1.7 us on the PC, as much
as ~67 interpreted instructions, so on the P4 ~13,000 clocks by the
interpreter's ~200 an instruction: at 4 MB about 4.6 G clocks of
translating and 3.4 G of interpreting fewer over this boot (~18 s of the
Tab5's core 1), for 2 MB more PSRAM and 230 KB more of block table. Kept
or halved heat only translates the last phase's code again at once and
fills the arena sooner. Not changed: the Tab5's free PSRAM after Start
isn't known here (2026-12-06: ~5 MB, before the DSP's translator took
~0.8 MB); `JIT_BLOCKS` may be set from the compiler's command line now.
