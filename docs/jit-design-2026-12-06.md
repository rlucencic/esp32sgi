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
refill handler. (All done by 2026-12-09 but the heat threshold, which
measured no better: "Where it stands" at the end.)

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

## Room for IRIX's working set; COP0 translated (2026-12-09)

Why: on the Tab5 each `sfplay` started with ~1 s of the machine at 5-8%
of real time (0.3-1.4 s of the speaker's made-up sound a play; the
console's `i` every 0.2 s put all of it between 0.6 and 1.3 s after the
command). Core 1 over just that window (three plays, 16,000 samples
each): translated code 31% (the shared routines 18%), the dispatcher 14%,
the interpreter 8%, reading code to translate 7%, critical sections 4%
(the caches' syncs after each translation and link), the TLB 3%, the
cache model 3%, waiting for the DSP 1.8%: the MIPS, not the DSP. The
translator's counts (`J`) over a play's first 1.5 s: 5,800-7,500
translations and a flush of everything; 1.57 M translations and 198
flushes in the board's 50 minutes since boot. The block table (8,192)
ran out first, at ~200 bytes a block, 1.6 MB of the 2 MB arena.

*Corrected 2026-12-09, later:* the single plays polled on the Tab5 here
and in the next section (the console's `i` every 0.2 s) were never played.
The script typed `T sfplay $f` without the `\n` that makes the Return, so
each "play" was IRIX echoing nine typed characters into the Console (~1 s
of the machine busy, 1.5-1.9 M instructions, gaps of its own), and the
lines piled up until the next Return ran them as one ("Undefined
variable"). That is where the "~1 s at 5-8%" and the window "between 0.6
and 1.3 s" came from, and the tables' rows "Sound gaps in the four plays",
"The busy part of a play's start" and "Failed translations a play" below.
The first of each three profiled plays ran that piled-up line; the other
two were real plays. What stands: the host's numbers, xdm's login, the
share in blocks and the counts by the warm-up play (typed with its
Return). Real single plays (24, the build of the boot profile below with
a knob for the sound's lead, polled from 0.4 s after the command): the
machine busy for 3.2-4.4 s; the speaker's made-up sound 507-744 ms a play
with the 300 ms lead (six plays), 277-1135 ms with 400-600.

**How much room IRIX wants** (sgi_host with LG1 and a serial login,
`audio start`, `sfplay` at 62 and 72 s; translations by 71.9 s, and in
the second play's start to 73.5 s):

| blocks, arena | translations | flushes | the 2nd play's start |
|---|---|---|---|
| 8,192, 2 MB (the Tab5's) | 732 k | 96 | 4,574 |
| 12,288, 2.4 MB | 519 k | 49 | 1,561 |
| 16,384, 3.2 MB | 388 k | 31 | 4,418 (a flush in it) |
| 24,576, 4.8 MB | 274 k | 18 | 345 |
| 65,536, 16 MB | 149 k | 9 | 125 |

Booting and logging in run a lot of code once; the desktop's own hot set
is ~6,000 blocks, so with 8,192 each flush threw it out and the next
start translated it again. A full flush and a FIFO arena cost the same
translations in the long run (the hot set's again once per wrap or
flush): only room helps.

**Where a block's bytes went** (that host run, 736,546 blocks of 5.33
instructions, 199.6 bytes each): exits 65.5, the clock's update before
them 28 (seven instructions inline), loads 35.5 (27 each), stores 21.1
(25.8 each), the branch and its slot 17.1, ALU 16, the pre-header 16.
Changed:

- **A block's end through one shared routine**: the clocks pending in
  t1, m->clk updated, t2 the clock less `m->chain_end` (the chain's
  check), one call; a linkable exit is `bge t2` and its slot instead of
  its own loads of the clock: 8 words instead of 11.
- **The exit's slot found, not stored**: 16 bytes before its record when
  the jal to the exit routine is one word (`JIT_SLOT_WORD` and a third
  word when it's two).
- **The pre-header without its nop**: `jit_rv_kill()` tells the one-word
  jal from the lui/jalr pair.
- **The shared routines in the arena's middle**: blocks below them first,
  then above (`j->lim`), so a 2 MB arena's every call is one jal (from
  its start half the blocks needed two).
- **16,384 blocks** (`JIT_BLOCKS`; the arena's room runs out first),
  8,192 hash buckets.
- **A block's words read as far as it goes** (32 `bus.peek`s for every
  translation and every failed one before).

150 bytes a block; the host's run to 73.5 s: translations 732 k -> 459
k, flushes 96 -> 40; RISC-V instructions a MIPS instruction 20.5 -> 21.5
(the shared routine's call and return at each block's end, and more of
the instructions in blocks).

**COP0 in kernel code.** What the interpreter still ran (the host, by
PC): IRIX's interrupt levels (0x800092D0: `mfc0 v0,Status`, two ALU
instructions, `jr ra` with `mtc0 v1,Status` in its slot: 14% of the
interpreted instructions; 0x8000936C `mtc0 a0,Status; jr ra; nop`: 8%),
the UTLB refill at 0x80000000 (`mfc0` Context and EPC, `lw`, `mtc0`
EntryLo, `tlbwr`, `jr k1` with `rfe`: 13%), the exception vector and its
checks of Cause and Status. A block in kseg0 or kseg1 runs in kernel mode
(a user-mode fetch there is an address error), where CP0 is always
usable, so there:

- **MFC0** a load's delayed write; Index, EntryLo, Context, BadVAddr,
  EntryHi, Status and EPC read inline, Random and Cause through
  `mips_cp0_read()` (the clock up to date: Random is the clock's, Cause
  the lines').
- **MTC0** through `mips_cp0_write()`; **the TLB's operations and RFE**
  through `mips_jit_cop0()` (the clock up to date: TLBWR's Random).
- **What ends a block**: MTC0 to Status or EntryHi, TLBR (EntryHi), RFE:
  out to the dispatcher, which looks at the interrupts and IsC/SwC, and
  the next entry takes the ASID and KUc again. In a branch's delay slot
  (`jr ra; mtc0 v1,Status`, `jr k1; rfe`) the branch's exits aren't
  linked.

The host's run to 73.5 s: 97.7% of the instructions in blocks (93.9%),
failed translations 236 k -> 11 k, the dispatcher's turns to the
interpreter 6.2 M -> 2.4 M; calls into C 0.024 -> 0.035 a MIPS
instruction (the CP0 helpers).

**Tests.** jit_test: MFC0 of every register, MTC0 to EntryLo and
Context, TLBP and TLBR at random; whole sequences (no branch lands
inside, no store into the code overwrites them): Status written back,
the caches isolated around a store and a load (IRIX's cache flushes), a
scratch page's mapping written by TLBWR or TLBWI (entries 32-63); the
test's own mappings moved to the wired entries 0-7 (a TLB holding two
different mappings for a page shuts down, mips.c, and the programs
stuck); user programs without CU0 half the time (CpU); CP0's registers
and a hash of the TLB compared; `JIT_TEST_ARENA_KB=8192` (the blocks out
of a jal's reach: the far forms). Eight bugs planted in the COP0
translation, seven caught; RFE not ending its block was equivalent (an
RFE is always in a JR's slot). Two planted in the far forms weren't
caught, equivalent by accident (a link written a word late is never
taken; t6 still held the routines' upper bits). IRIX in lockstep
(`SGI_JITEXACT`, `SGI_FETCHHIT`, `SGI_NOWAIT`, LG1): the boot to 40 s,
1,016,597,939 instructions and the same state as the interpreter.

**On the Tab5** (each build flashed, started, xdm's login timed, root
logged in, the Console clicked, a play to warm up, then four single
`sfplay`s with the console's `i` every 0.2 s and `J` around each, then the
busy window profiled; the previous build (the DSP's MOVEC work) against
this one):

| | before | after |
|---|---|---|
| Start to xdm's login | 261 s | 215 s |
| Sound gaps in the four plays | 289, 156, 111, 121 ms | 156, 22, 22, 32 ms |
| The busy part of a play's start | 1.0-1.2 s | 0.8-1.0 s (more instructions in it) |
| Instructions in blocks (`J`) | 89.6% | 96.9% |
| Flushes by the first play | 163 | 78 |
| Failed translations a play | ~3,000 | ~35 |

Core 1 from 0.4 to 1.2 s after the command (three plays, 16,000 samples
each): the interpreter 14.2% -> 4.6%, the dispatcher 11.2% -> 7.2%, the
caches' syncs 6.8% -> 4.2%, the cache model 6.0% -> 3.8%, reading code
5.6% -> 3.2%, translating 3.5% -> 1.4%; idle 0.2% -> 11.5% (the busy part
ends sooner; the window then holds the DSP's catch-up, `dsp_join` 27%).
(The gaps' and busy rows: typing, not plays; see the correction above.)

**What's left** (the host's run, the dispatcher's 37.2 M turns): JR, JALR
and exceptions 51%, fixed exits not linkable 25% (another page of mapped
code, a load in flight, a block-ending COP0 in the slot), the chain's 64
clocks 11%, the interpreter 6.5%, not linked yet 2.7%.

## Indirect jumps through a table (2026-12-09)

Why: the dispatcher's 37.2 M turns in the host's run to 73.5 s (LG1, a
serial login, `audio start`, `sfplay` at 62 and 72 s), split by what
ended the chain (a record flag for JR/JALR exits, the block's mode, its
slot):

| what ended the chain | share |
|---|---|
| a user program's JR/JALR (kuseg: IRIX's PIC libraries, `jalr t9`, `jr ra`) | 26.3% |
| a kernel JR/JALR to kseg0/kseg1 | 19.3% |
| a kernel `jr` with RFE (or another block-ending COP0) in its slot | 4.5% |
| exceptions | 1.1% |
| a fixed exit not linkable | 25.0% |
| a linked chain's 64 clocks | 11.5% |
| the interpreter (no block, delay slots, IsC, interrupts) | 9.6% |
| a linkable exit not linked yet | 2.7% |

So user programs' indirect jumps were the larger part (the earlier note
said "mostly kernel returns": wrong). A table by target simulated in the
dispatcher (direct-mapped by `(va >> 2)`, refilled at each miss): 1,024
entries would have taken 90.0% of the kernel's and 95.5% of the user
programs' (VA and ASID), 2,048 94.0% and 96.4%, 4,096 97.2% and 97.0%.

**The table** (`jit_jr_t`, 1,024 entries of 16 bytes, among the shared
routines in the arena's middle: one `lui` reaches all three words): the
target's VA, its physical page, its block's entry. A JR's or JALR's end
(`jr_exit()`: the clocks pending in t1, a call of `s_rjr`, the record:
four words where the old end took six) goes to the shared routine, which
adds the clocks (the tail's work), checks the chain's time, works out
the target's physical page (kseg0 and kseg1 by arithmetic, in kernel
mode only: s7, KUc; kuseg from the TLB's recent lookups, the key with
the ASID (s6), valid; kseg2 or a lookup not there: out) and jumps to the
entry's block if the VA and the page are the target's, the instructions
counted in s2 as a link does. Else out to the dispatcher with m->pc the
target and `JIT_JRT` in the record: the dispatcher fills the entry with
the block it then finds there. Not through the table: a JR leaving a load
in flight, or one whose slot holds a block-ending COP0 (`jr k0; rfe`: the
mode the routine checks changes). A flush empties the table; a dropped
block's entry is emptied (a stale one would only reach the dispatcher by
the dead block's pre-header). `SGI_JITNOJR` (sgi_host) turns it off to
compare.

**The host** (the same run, `SGI_JITNOJR` against the table):

| | before | after |
|---|---|---|
| the dispatcher's turns (chains run) | 33.7 M | 21.4 M |
| instructions a chain | 17.4 | 27.4 |
| JR/JALR the table may take, out to the dispatcher | 17.0 M | 2.6 M (misses) |
| RISC-V instructions a MIPS instruction (blocks only) | 22.24 | 21.80 |
| MIPS instructions to 73.5 s | 627.9 M | 628.2 M |
| the wait-loop skip's time passed | 44,209 ms | 44,219 ms |

The instruction counts and the wait loops' time as before (the
2026-12-07 lesson: longer chains mustn't hide IRIX's idle loop). IRIX in
lockstep to 40 s: 1,016,597,939 instructions and the interpreter's
state, with 1.55 M JR misses and 715 k entries filled on the way.

**Tests.** jit_test's JR and JALR had gone only to the loop's end. Now
also: to its kseg0/kseg1 alias (kernel programs: two VAs with the same
page and the same table index); to kseg0 from user mode (r30), which the
table holds from the handler's own JR (the handler now reaches its body
through `jr k1`) and must still be an address error (the handler then
goes on at the loop's end); a loop of one block through its JR alone
(the chain's time checked only there); and in a quarter of the user
programs calls (`jalr r31`) of a landing page mapped by ASID, ASID 0's
returning (`jr r31`), ASID 5's returning with a count in gp, or (half
of them) ASID 5's the same page invalid (a fetch's TLBL in kuseg: the
handler goes back to ASID 0 and runs the instruction again), each call
after an `mtc0` to EntryHi (a branch between, so the JR starts a block),
loads through r24 looking the landing's page up in the ASID then. The
user programs moved to 0x00180000: at 0x00100000 their pages shared the
TLB's recent lookups' slots 0 and 1 with every data page the test uses,
so a user target was never found there and every check behind it went
untested. Ten bugs planted in the table's code, all caught: the page
not compared, the VA not compared, the ASID not in the lookup's key, the
V bit unchecked, kseg0/1 taken in user mode, no chain's check, an
instruction counted wrong, the table not emptied at a flush, a JR with
RFE in its slot or with a load in flight through the table. Each of the
first four needed a test change to be caught (the trace of each miss's
deciding check showed which never decided anything): the landing first
ended a pass, an ASID change's lookup always evicted the other's before
the next JR, and the MTC0 took the JR with it into the interpreter.
`JIT_TEST_SHOW` crashed on a case without an I-cache (a tag read through
NULL): fixed.

**On the Tab5** (as before: flashed, started, xdm's login timed, root
logged in, a play to warm up, four `sfplay`s polled, the busy window
profiled; the COP0 build against this one):

| | before | after |
|---|---|---|
| chains run by the first play (`J`) | 45.5 M, 17.6 instructions each | 29.8 M, 27.0 each |
| Start to xdm's login | 215 s | 215 s |
| sound gaps in the four plays | 156, 22, 22, 32 ms | 41, 214, 72, 55 ms |
| the busy part of a play's start | 0.8-1.0 s | 0.8-1.0 s |

A third fewer dispatches, as on the host, and nothing else measurably
different: the gaps vary between plays as much as between the builds
(22 to 214 ms with either). Core 1 over the busy window (three plays,
16,000 samples each): the dispatcher (`mips_jit_run`) 7.2% -> 6.6%,
translated code 15.4% -> 17.8%, the interpreter 4.6% -> 3.2%, critical
sections (the caches' syncs) 4.2% -> 5.8%; the wait for the DSP's
catch-up (`dsp_join`) 27% -> 25% and idle 11% of it either way. The
dispatcher had been ~7% of core 1 there: a third of it is ~2%, under the
plays' spread. (The gaps' and busy rows were typing, not plays: the
correction in the section before.)

**What's left** (the same host run with the table, 24.95 M turns where
there were 37.2 M): fixed exits not linkable 37.5% (9.35 M, as many as
before), linked chains out of their 64 clocks 25.5% (6.35 M: longer
chains meet the limit more often) and JR/JALR at it 3.8%, the
interpreter 14.3% (no block 9.7%, delay slots, IsC and interrupts 4.6%),
JR/JALR the table didn't have 6.6%, `jr k0; rfe` and exceptions 8.4%,
links not made yet 4.0%.

## The boot profiled; the wait check's reads (2026-12-09)

The JR table changed nothing on the board, so before the next step (MIPS
registers in RISC-V registers, first in the list below) core 1 was
profiled over a whole boot instead of a play's start: IRIX halted from its
Console, the machine reset (the console's `r`; the PROM boots IRIX by
itself), then every 5 s until xdm's login showed on the panel the
translator's counts (`J`), the CPU (`i`) and 16,000 samples of core 1
(`p`): 42 slots, 672,000 samples, ~210 s. Translated code was named apart
from the shared routines in the arena's middle (their offsets from a host
build, the base from the samples: none in the JR table, dense in the ~4
KB after it):

| core 1 over the boot (JR table build) | share |
|---|---|
| the shared routines: SW 8.6%, LW 5.9%, a block's end 2.0%, JR's end 1.5%, the rest 3.3% | 21.3% |
| idle (IRIX waiting: ~60-65 s and ~185-195 s mostly) | 13.9% |
| the blocks' own code | 12.9% |
| the CPU's C: the caches' refills 2.8%, the interpreter 2.6%, the TLB 2.4%, the helpers | ~10% |
| the dispatcher (`mips_jit_run`) | 9.2% |
| the wait-loop check (`mips_wait_check`, `mips_peek_insn`, its share of `peek_translate` and `bus_peek`: what the later boots no longer spent there) | ~9% |
| critical sections (the caches' syncs among them) | 5.0% |
| the machine's bus (`bus_read` 2.9%, `bus_fetch` 1.0%) | ~4% |
| the SD card's driver (`ets_delay_us`) | 3.7% |
| waiting for the DSP; translating | 2.1%; 2.0% |

So registers kept in RISC-V registers would work on 12.9% of the boot,
less than the routines the blocks call (21%) and not much more than the
wait check took. The SW routine's samples lie just after its four byte
stores into the emulated RAM in PSRAM (big-endian, a byte at a time) and
its store of the bus's last word: memory's time, not instructions'. And
the boot log says why the loads' and stores' routines wait at all: the I-
and D-cache's arrays (64 + 64 KB) are in PSRAM, `internal_first()`
keeping 180 KB of internal RAM for the runtime, so every LW reads a tag
and a word there and every SW writes both.

**The wait check.** It ran every 64 instructions (at a chain's end in
the translator), and a check that found no loop had read 32 instructions
ahead of the PC through `mips_peek_insn()`, each word translated, looked
up in the I-cache and read through the machine's peek: three calls a
word. sgi_host's IRIX to 72 s with plays: 9.8 M checks, 3.18 M of them
scanning and finding no loop. Now (mips_wait.c's `read_insn()`) a check
translates a page once (the TLB and the status can't change inside it),
reads a word from the I-cache as before or else straight from the page's
bytes in the bus's `ram` (the memory its peek reads), inline; and the
stretches remembered quiet after a check that found nothing went from 32
to 256 (`MIPS_WAIT_QUIETS`; 3.5 KB more of the machine in internal RAM:
185 KB left): IRIX's busy code spreads over more than 32, and their
evictions sent checks back to scan.

The reads give the same words, so the same decisions: sgi_host's IRIX run
to 72 s (login and three plays typed at fixed machine times) and the
interpreter's to 60 s came out the same as before to the instruction,
the exception, every wait-check count and the sound's samples. The
larger table changes which checks run, not what a check decides: the
translator's run the same (1,319,327,857 instructions, 20,519 skips;
scans that find no loop 3.18 M -> 2.07 M, passes that fail 0.65 M ->
0.44 M; its RISC-V instructions 0.16% more: fewer checks leave other
entries in the TLB's recent lookups, which the translated loads use too),
the interpreter's one skip of 14,586 a little later (9 instructions more,
the same sound). 1,024 and 2,048 stretches saved little more (1.84 M,
1.54 M): the quiet's time runs out.

programs.py's wait-loop tests had their code in kseg1 and the shim's bus
had no `ram`: the new reads went untested. The shim offers its RAM as
`ram` now, and three cases are new: a loop in kseg0 whose code memory
changed under the I-cache (skipped by the cached words) and the same code
then through kseg1 (memory's words: it stores, no skip), a loop across a
page's end with its two pages mapped apart above 64 KB, and a loop in
the PROM (through the peek). Seven bugs planted in the reads, all caught
(no I-cache, one translation for both pages, RAM little-endian, no peek
for the PROM, the page's offset lost, the I-cache read for uncached
code, the RAM unit's offset cut to 64 KB); the last two only once the
kseg1 case and the higher pages were added.

**On the Tab5**, the boot profiled the same way from Start (IRIX halted
from its Console before each flash):

| | JR table build | the reads alone | the reads inline, 256 stretches |
|---|---|---|---|
| the wait check (with its share of the peeks) | ~9% | ~11% | 4.5% |
| Start (or the reset) to xdm's login | ~215 s (206-211 s from the reset) | 211-218 s | 201-207 s |

The first try moved the samples, not the time: `read_insn` took 7.5% of
core 1 alone, ~1% on each of its ~70 instructions (a call that saved six
registers, the RAM unit worked out every word), no less than the three
calls it replaced. Inline, with the page's bytes kept and a third fewer
scans, the check went to 4.5% and the boot ~10 s shorter (the login's
time seen every ~7 s: within a few seconds). The console's `J` now
prints the wait check's counts (skips, countdowns, the checks without a
skip by why): this boot from Start to the login 18,761 skips, 926 k
scans that found no loop, 4.76 M checks quiet.

## The loads' and stores' routines measured (2026-12-09)

Two boots more, profiled as above, to tell the routines' memory from
their instructions before changing them:

- **SW's word in one store** (the value's bytes reversed in registers,
  ten instructions without Zbb, then one `sw` instead of four `sb` into
  the emulated RAM): the routine 10.2% -> 7.6% of core 1, its hottest
  instruction (just after the RAM's stores) ~10,000 -> ~2,700 samples,
  but the blocks' own code 13.9% -> 16.9% and the login as before
  (201-206 s). The store buffer only moves the wait to the next access
  that meets it: the emulated RAM's own writes into PSRAM cost the same
  as one store or four. sgi_host the same run with 3% more RISC-V
  instructions. Not kept.
- **The D-cache model's arrays in internal RAM** (a measurement build:
  64 KB past `internal_first()`'s reserve, the DSP first): 121 KB left
  at power-on, 10 KB after Start, 1 KB of DMA-capable RAM; the PROM
  never started IRIX (at BFC0B4A4 for 5 minutes: the SD card's
  transfers need that RAM). The runtime's reserve is real, and the L2
  cache (256 KB, `CONFIG_CACHE_L2_CACHE_256KB`) can't grow either.
- **LW's samples by instruction** (the committed build's boot, 45,000 of
  them): ~1.5% on each of its ~40 instructions (a user address's look
  in the TLB's recent lookups ~20 of them), 19% on its first two (the
  call from the block), 9.5% just after the D-cache tag's compare (the
  tag's load from PSRAM): ~0.7% of core 1 waiting for the model's
  arrays. Its time is instructions and the call.

So what's left in the routines is SW's RAM (the machine's own memory in
PSRAM: inherent), LW's instructions and the calls into them; and the C
behind them (`refill`, `bus_read`, `load`, the TLB's C lookups: ~10% of
the boot, some of it the interpreter's) where a load misses the D-cache.

What else the same data and two host runs showed (sgi_host's IRIX to 72
s with plays: 1.32 G instructions, 46.6 M chains):

- **Translated code's calls into C** (rvsim's `RVSIM_CALLS`): 47.9 M, of
  them `mips_jit_lw` 20.2 M (LW's slow way: a D-cache miss, a lookup the
  TLB's recent ones don't have, uncached), `mips_cp0_write` 12.0 M,
  `mips_jit_lbu` 4.3 M, `mips_jit_cop0` (the TLB's operations) 2.7 M,
  `mips_jit_hilo_wait` 2.2 M, `mips_jit_sw` 1.5 M.
- **MTC0** by register: Status 7.52 M (only IEc and IM changed 6.39 M,
  an interrupt deliverable after only 2,404 of them; nothing changed
  0.70 M), EntryHi 1.85 M, EntryLo 1.77 M, Index 1.16 M. A write to
  Status or EntryHi ends its block, out to the dispatcher: ~20% of the
  chains. Status's interrupt bits alone could go on inside the block (the
  block's state from CP0 the same: KUc, the ASID, the caches), out only
  when an interrupt becomes deliverable (the interpreter takes it before
  the next instruction); EntryHi with the same ASID likewise.
- **The dispatcher's own time** (core 1's samples in `mips_jit_run` by
  source line): a third in `lookup()`'s walk of the hash bucket (`hash`
  32 KB and the blocks' records 448 KB, both in PSRAM with the
  translator's state; 8,192 buckets for up to 16,384 blocks): two or
  three PSRAM reads a turn, ~3% of core 1. ~400 P4 clocks a turn in all
  (~10% of core 1 at ~100 k turns a second while booting).

## The D-cache's refills and uncached loads inline (2026-12-10)

Item 1 of "Where it stands" below: a load that missed the D-cache left
its routine for C (`emit_slow()`, `mips_jit_lw()`, `load()`, which
translated the address again, `refill()` and the bus's `read` four times,
`be_get()` a word: ~3% of core 1 each in `refill` and `bus_read` over the
Tab5's boot). The loads' routines now refill a miss in the bus's RAM
themselves (`emit_refill()`): the block's four words read from the unit,
their bytes reversed (nine instructions without Zbb), tags and data
written, the bus's read wait for each added to the clock, then on to the
hit's path. The same routines read RAM uncached (`emit_load_ram()`: kseg1
and the TLB's uncached pages, what `emit_translate()` already found for
the stores). `mips_bus_t.ram_read_wait` says what such a read costs (the
IP12's WAIT_RAM): a read of the bus's RAM must be its bytes and that wait
only. Anything else (a unit not RAM, a device, the PROM) goes to C as
before.

- **Exact**: jit_test 3000 + 1000 of 0 different; 14 bugs planted in the
  new code, all caught (the bytes' order, the wait, a tag, the block's
  alignment, the unit's check, the clock's carry, a word short, LB, LH
  and LHU's extension and order, the offset in the unit); IRIX in
  lockstep (`SGI_JITEXACT`, `SGI_FETCHHIT`, `SGI_NOWAIT`) to 40 s:
  1,016,597,939 instructions and the interpreter's state, as before.
- **Calls into C** (sgi_host to 150 s, rvsim's `RVSIM_CALLS`): 21.4 M ->
  16.5 M with the refills -> 13.4 M with the uncached loads; LW's 9.0 M ->
  4.9 M -> 3.0 M, LBU's 1.65 M -> 0.54 M. LW's slow calls left: device
  registers 1.45 M, the TLB's recent lookups missing 1.29 M (real TLB
  misses mostly), the PROM uncached 0.24 M; no D-cache misses.
- **The Tab5** (each build flashed, its boot profiled from Start, six
  real plays after a warm-up; before: the same CPU's boot profile and
  the 300 ms lead's plays of 2026-12-09):

| | before | refills | + uncached loads |
|---|---|---|---|
| Start to xdm's login | 204.5 s (201-208) | 198.5 s | 198.9 s |
| `refill` + `bus_read` + `load` in C, core 1 | 7.5% | 3.6% | 2.6% |
| the CPU's C paths ("other") / the machine | 10.2% / 7.0% | 9.0% / 5.0% | 7.5% / 4.6% |
| translated code and routines | 38.7% | 43.5% | 44.6% |
| instructions by 120 s after Start | 363 M | 383 M | 389 M |
| a play: busy (avg) | 3.6-4.0 s (3.7) | 3.4-4.0 s (3.6) | 3.4-3.8 s (3.6) |
| a play: the speaker's made-up sound (avg) | 507-744 ms (651) | 339-774 ms (557) | 389-682 ms (547) |

About 5% of core 1 left C, a little of it back as the routines' own
instructions; the boot ran ~7% further by 120 s and reached the login a
few seconds sooner (the profile's grain is ~5.5 s), and a play's start
moved by less than the plays vary. What's left of `refill` (1.3%) and
`bus_fetch` (1.1%) is the I-cache's: the interpreter's steps (3% of the
instructions) miss there, since translated code doesn't fill the
I-cache's model (the translator's rule: cached fetches all hit), and
each miss reads 16 words through the bus's `fetch`.

## A play's start by phase; cheaper code syncs (2026-12-10)

**Profiled by phase** (a script holding the console: `J`, `T sfplay $f\n`
with its Return, at 0.45 s `p 32000 <core>`: 1.6 s of samples at 20 kHz
in time order, cut into 0.2 s slices; six plays a core, the refills'
build). The made-up sound grows from 0.8 to ~2.1 s after the Return (the
300 ms lead drains first), in two phases:

| after the Return | core 1 | core 0 | the machine | the made-up sound |
|---|---|---|---|---|
| 0.45-~1.3 s | the MIPS's own work ~75-80%, the DSP's waits 6-16% | idle 55-76% | 7-10% of real time | ~80% of it |
| ~1.3-2.1 s | waiting for the DSP (`dsp_join_from`) 55-69% | idle 4-16%: the DSP | ~0.85 of real time | ~20% |

So the MIPS sets most of a play's latency, and the DSP the rest: the
catch-up it limits starts below real time. Core 0 over steady playback
(3.0-4.6 s) has the same functions in the same shares, idle 15-29%: the
DSP takes ~0.75-0.8 ms of core 0 for each emulated ms, so the machine
can't run much over 1.25 of real time with sound playing; its biggest
costs are `interrupts()` (13-15%), words outside blocks (`jit_words`
8-10%) and its dispatcher (7-8%). The first phase on core 1: the new
code (translating, its syncs, the interpreter before code is hot, the
interpreter's I-cache refills) ~22%, the loads' and stores' routines
~19% (SW ~9%, LW ~8.5%), the dispatcher ~12%, the blocks' code ~12%, the
TLB in C ~7%, the DSP's waits ~6%, the wait check ~3%. (The earlier
timeline's "the MIPS's burst, not the DSP" holds for that phase only.)

What was done about the new code's cost:

- **The code syncs** (`sync_code()`): `esp_cache_msync()` wrote a new
  block through the L2 cache out to PSRAM and dropped it from the L2, two
  critical sections over both cores a sync, and the block's first run
  read it back from PSRAM. The P4's L2 holds PSRAM's code and data alike,
  so the L1 D-cache's lines written back into it and the L1 I-caches'
  dropped are enough (`cache_ll_l1_writeback_dcache_addr()`,
  `cache_ll_l1_invalidate_icache_addr()`, under ESP-IDF's cache
  operations' lock, which core 0's syncs take too). Core 1 in critical
  sections 7.1% -> 3.9% over a play's start, 5.0% -> 2.6% over the boot;
  the boot 5% further by 120 s, xdm's login 198.9 -> 186.8 s after
  Start. The host has no caches: the board booting and playing ~60 times
  is the check.
- **The interpreter's refills from the bus's RAM** (`refill()`, MIPS_JIT
  builds: `mips_bus_t.ram_read_wait` now covers fetches too): IRIX's
  interpreted boot to 40 s the same as before to the instruction, with
  and without `SGI_FETCHHIT`; two planted bugs caught by that run. On the
  board little: the time is the 64-byte blocks' PSRAM reads, not the bus
  callbacks.
- **The heat threshold** (a measurement build's `J h N`, 24 plays
  interleaved): 16 runs before translating (`JIT_HOT`) made 535 ms a play
  on average, 8 523 ms, 4 581 ms (one play of 3.1 s left out), 2 582 ms,
  translating ~6,000, ~9,600, ~14,000 and ~15,800 blocks a play; 32 and
  64 drowned in the drift below. It stays 16. (The counters were never
  cleared after a translation, so the threshold held for few PCs:
  "A play's start with room; the heat counters" below.)
- **An exit seen before a flush** (found by reading the dispatcher): its
  slot was linked after a translation that had flushed, into memory a new
  block may hold by then (~1 in 10,000 flushes: a new block over that
  slot). Linked now only if no flush came between (`pend_flushes`).
  jit_test with arenas of 56 and 64 KB (flushes inside cases) passes
  with or without it: the test doesn't reach the case.

## The arena's room (2026-12-10)

**One flush a play.** The plays above drifted worse (made-up sound 640-940
ms, translations 10,000-13,000 a play), and the counts said why: the
2 MB arena was full (1,895 of 2,026 KB, 12,650 blocks) and flushed once a
play, ten flushes in ten plays, so every play's start translated IRIX's
working set again (the kernel's, the X server's, xwsh's, `sfplay`'s).
Right after the boot, while there was room, plays translated 1,000-8,800
blocks and made 350-550 ms. (A first count read the DSP translator's "5
flushes" on the same console line and showed none.) The host, plays on a
serial login, settles at ~500 translations a play: no block of a new
process turned up at another physical page with the same code (0 of
~488,000 translations), so the cost is the flushes, not new copies.

**On the host's desktop** (as the board: LG1, xdm's login by
`SGI_KTYPE='170000:root\r'`, the Console's icon opened by `SGI_MOUSE`
(nine moves of -20,-19 and four of -4,-4 from 250 s, a double click),
the pointer into the window (13 moves of 0,20 and 5 of 0,4 from 262 s),
then `/etc/init.d/audio start` (on the host the audio system needs it),
`set f=...` and ten `sfplay $f` 10 s apart from 290 s; translations a
play by `SGI_JITARENA`, `*` a flush):

| arena | the ten plays |
|---|---|
| 2 MB | 11,561 10,174* 1,353 2,737 3,927* 8,051 2,846 8,623* 15,915* 1,291 |
| 2.5 MB | 8,632* 9,071 1,572 632 615 360 413 7,113* 3,437 5,080 |
| 3 MB | 12,243 1,917 791 107 484 386 397 371 3,359 147 |
| 4 MB | 5,843 747 468 349 397 297 352 2,838 63 224 |

**Dropping the oldest part instead** (tried, not kept): the arena in four
segments filled in turn, the next one dropped alone when the current one
filled, the links into it from the others logged as made and undone (a
slot back to `j +12, nop, nop`), the JR table's entries into it emptied;
exact (jit_test with a 96 KB arena and a segment's room of 22 KB: 1,773
segments dropped, 278 links undone, eight planted bugs caught; IRIX in
lockstep to 40 s at 2 MB and at 400 KB, 58,923 segments dropped). But
it translated more: on the host's serial plays at 1.5 MB (as the board at
2 MB) every play 11,700-12,700 against 2,600-12,400 with the full flush,
and at 2 MB 280-4,600 against 130-7,100. A play's code is a cycle larger
than what's left: dropping the oldest drops what the next play needs
first, every block misses; a full flush at least keeps the cycle's first
part. Keeping blocks by use would meet the same cycle. What helps is a
working set that fits.

**What the Tab5 gives** (650 KB of PSRAM free after Start): the DSP
translator's code 512 -> 320 KB (hdsp.lod playing keeps ~210 KB of
blocks: a scratch build's count), the blocks' records 28 -> 20 bytes
(`dead` was written and never read; the buckets' links 16-bit indices),
so 18,432 blocks take 360 KB instead of 16,384 taking 448 KB, and 16,384
buckets of 16 bits each the 64 KB 8,192 pointers took; the arena 2,624 KB
(`main.c` tries 2,624, 2,048, 1,024 KB). Past 2 MB the blocks at the
arena's ends are out of a jal's reach from the routines: their calls
take the far forms (tested by `JIT_TEST_ARENA_KB=8192`). 432 KB of PSRAM
left after Start. IRIX in lockstep at 2,624 KB as the interpreter; on the
host's desktop 2 flushes in ten plays against 5 at 2 MB.

**The Tab5** (16 plays after the login):

| | 2 MB | 2.56 MB |
|---|---|---|
| plays that flushed | 10 of 10 | 1 of 16 |
| translations a play without a flush | (every play flushed) | 150-1,000 |
| the speaker's made-up sound a play | 640-940 ms | 264-343 ms (plays 2-8, 12-16) |
| busy a play | 3.4-4.2 s | 3.0-3.6 s |

The first play after the login 1,134 ms (`sfplay`'s first start). The one
flush came in play 8 (15,800 blocks, 2,375 of 2,602 KB): plays 9-11
translated 4,300-10,500 each and made 530-560 ms, then ~300 ms again.
Play 10 made 5.7 s: its start was as the others, then from 3.8 s after
the command something in user code and the shared libraries ran flat out
to the window's end, nothing new on the screen (not the play's start;
unidentified). xdm's login 188.0 s after Start. A flush now and then is
left: ~3 MB would need LG1's second picture copy (1.6 MB), smaller blocks
or less free PSRAM.

## A play's start with room; the heat counters (2026-12-10)

**The first phase profiled again** (the 2.56 MB build, four plays without
a flush, core 1 from 0.45 to 1.05 s after the Return): the loads' and
stores' routines 36.6% (SW 13.7%, LW 12.6%), the blocks' own code 19.6%,
the dispatcher 11.8%, the wait check ~8.3% (`mips_wait_check()` 5.7%),
the DSP's waits 7.3%, the TLB's scans in C ~5% (`tlb_search()` 3.4%,
`peek_translate()` 2.8% in the next build's profile), the new code ~4%
(~22% before the room: the flushes). Inside SW ~5% of core 1 was the
emulated RAM's byte stores waiting; inside LW the refills ~3.7%, the TLB's
lookup ~3%, the call's entry ~2.4%. Four steps came of it:

- **The TLB's entries by VPN** (`mips.h`'s `tlb_vpn`): 64 buckets of two
  words, a bit an entry, the bucket from the VPN's bits (`(vpn >> 12) ^
  (vpn >> 18)`, 6 bits). Only entries with the VPN can match it, so
  `tlb_search()` and `peek_translate()` look at the bucket's entries in
  order (the lowest bit by a de Bruijn table: the P4 has no ctz, and
  libgcc's would run from flash) and find what the scan of all 64 found,
  the shutdown's two matches included. TLBWI and TLBWR take the entry out
  of its old bucket and into the new one; `mips_tlb_changed()` makes the
  index again (`tlb[]` written directly). The interpreter's IRIX to 200 s
  the same to the instruction and the exception (643,723,990 and
  874,081), the translator's to 60 s too; four of six planted bugs caught
  by programs.py and jit_test, a fifth (peek's bucket) only by IRIX's run
  (its wait counters), the sixth (a stale bit left in a bucket) harmless,
  as it should be. On the Tab5 `tlb_search()` 3.4 -> 1.0% of the phase,
  `peek_translate()` 2.8 -> 1.4%; xdm's login 187.0 s after Start, the
  second phase 1.18 -> 1.11 s after the Return.
- **No wait check where one found no loop**: a chain that runs out of
  time was checked at once for a wait loop (the 2026-12-07 lesson), but
  long chains run out of time in straight code too, and the same blocks
  were scanned again and again (15,500 scans that found no loop a play),
  besides the check after every other chain's MIPS_WAIT_EVERY
  instructions. Now only a chain that ran out of time is checked, and a
  block where a check found no loop starting (no branch back within
  MIPS_WAIT_MAX instructions: its code's, so as long as the block lives)
  is marked (`JIT_NO_WAIT`, r0's bit in `reads0`) and not checked again.
  A loop the check can pass has only branches and J, all linked once
  translated, so it still runs as such a chain. `SGI_JITEXACT` checks as
  before. The host's desktop with ten plays: checks 14.2 M -> 4.5 M,
  scans without a loop 1,559,021 -> 77,857, skips 483,845 -> 483,790, its
  time passed 89.6% the same, the last screens alike. On the Tab5
  `mips_wait_check()` 5.7 -> 1.1% of the phase, 130-350 scans without a
  loop a play, the second phase at 1.04 s, the made-up sound 193-240 ms a
  play without a flush (264-343 before), xdm's login 182.0 s.
- **SW in one store**: the word byte-swapped in registers and stored
  once into the emulated RAM instead of four byte stores (`emit_store_ram()`;
  SB and SH as before). Three planted bugs caught by jit_test; the host's
  run the same, 2.4% more RISC-V instructions. On the Tab5 SW's share
  17.1 -> 11.7%, the blocks' own 21.2 -> 25.3%: the PSRAM write's wait
  moved to the next instruction that met the full write buffer (as
  2026-12-09's "one store or four alike" said). The second phase at 1.03
  s, the made-up sound 197-234 ms a play: the same. Kept (one write into
  PSRAM instead of four, no slower).
- **LG1's copies smaller, the arena 3.5 MB**: the presenter's two copies
  of the picture are a double buffer (`frame_state`'s LATEST and SHOWN:
  one is read while the next is written), so neither can go; but the
  renderer reads only the pop-up planes' two bits of the auxiliary
  planes, so the copies keep those packed, four pixels a byte, and a
  flag a row with none (`pup_any`: drawn without looking). The copies
  3.1 -> 1.9 MB; the arena 3,584 KB (`main.c` tries 3,584, 2,624, 2,048,
  1,024 KB) and 24,576 blocks' records. chips_test renders every row from
  a copy and live (random planes, the VC1's DID tables and the xmap, 40
  fills) and compares them: three planted bugs caught. IRIX in lockstep
  at 3,584 KB as the interpreter. On the Tab5 690 KB of PSRAM left after
  Start, 184 KB of internal RAM; xdm's login 175.7 s; the root menu's
  pop-up as before. Twenty plays: one flush (play 9: plays 9 and 10 made
  2.4 and 2.7 s of sound up), and the arena full again at the end
  (22,541 blocks, 3,540 of 3,562 KB).

**What fills the arena** (a host build counting each block's runs and
the play it last ran in; the desktop's ten plays at 3.5 MB): after a
flush just before the plays the arena filled again with 17,800 blocks
(3.1 MB). Of the 19,072 blocks at the end, 71% of the bytes had run in
the last play, 77% in the last three; 3,955 blocks (737 KB) never ran
again after the play that translated them; by runs since their
translation 12% of the bytes ran at most once, 44% at most 16 times, 62%
at most 64. A threshold of 32 or 64 runs (`SGI_JITHOT`) hardly changed
that, which a threshold should have. The reason was in the counting:

**The heat counters were never cleared.** A PC is translated after
`JIT_HOT` (16) runs in the interpreter, counted in `JIT_HEAT` byte
counters by its address's hash (4,096). A translation left its counter at
16, so every other PC on that counter (~5 of IRIX's hot PCs a counter)
was translated at its first run; after the boot nearly all counters sat
there, and the threshold applied to the first PC on each only. (So the
threshold's measurement above, 16 against 8, 4 and 2, measured little.)
Now the counter is cleared when its PC is translated, or turns out not
to be translatable there, and there are 16,384 counters (16 KB). The
host's desktop with ten plays at 3.5 MB:

| | before | cleared | cleared, 16,384 counters |
|---|---|---|---|
| translations | 667,789 | 170,085 | 147,692 |
| flushes (all while booting) | 37 | 14 | 13 |
| the arena at the end | 3,070 KB | 2,503 KB | 2,417 KB |
| instructions in blocks | 98.5% | 97.9% | 98.0% |

The CPU's tests pass; IRIX in lockstep at 3,584 KB as the interpreter.

**The Tab5** (twenty plays after the login): xdm's login 176.5 s after
Start (141,751 translations by then, 13 flushes, 1,631 KB in use), 674
KB of PSRAM left. No flush in the twenty plays: 88-718 translations a
play, the arena 2,920 of 3,562 KB at the end (18,855 blocks). The made-up
sound: the first play 1,056 ms (`sfplay`'s first start), plays 2-8
180-279 ms, play 9 4,083 ms, plays 10-20 186-250 ms. Play 9 was no flush:
from 2.0 to 6.6 s after the command a user program ran flat out (PCs at
0x0040xxxx and in the shared libraries at 0x0E60xxxx and 0x0FABxxxx,
~850,000 instructions every 0.2 s), as in the 2.56 MB measurement's play
10 and the host's bursts of ~3,000 translations at play 8 or 9.

**The burst is IRIX's `objectserver`** (Cadmin's system-management
object server, started by /etc/init.d/cadmin): the PCs at 0x0049-0x004A
are only its code (0x00400000-0x004A4000) among the programs linking
libCadmin (0x0E5F0000), with libC (0x0F8B0000) and libc (0x0FA90000).
On the Tab5 at rest it comes about every 6 minutes (363.6 s apart twice;
6 minutes after the previous one ended once), 0.6-4 s long, the machine
at ~15% of real time meanwhile (~900,000 instructions every 0.2 s), so
the speaker's made-up count climbs even with nothing playing. `ps` gave
it 12 s of CPU; `par -s -SS -p` over one: a thread woken
(`ioctl(UIOCUNBLOCK)`), ~3,900 locked updates of its memory-mapped
database (7,800 `sigprocmask`, 123 `time`, 55 `msync`), then four
messages to famd, `stat` of /etc/mtab and /etc/fstab, `statfs /`. The
board's disk has more for it (/var/Cadmin/data/database 81,920 bytes,
written by each run, against the host copy's 53,248): the host's stayed
at 2 s of CPU for 11.5 minutes after the login, with a CD-ROM and a
floppy attached and with today's date (`SGI_TIME=now`). Core 1 over a
burst's first 1.6 s: the routines 42.9% (LW 15.9%, SW 13.2%, the JR
table's lookup 6.7%), the blocks 26.7%, the dispatcher 14.8%, the TLB in
C ~6%; ~20 M instructions in 2.9 M chains, ~7 instructions a chain
(31.8 on average since the boot): a C++ program's calls cross pages,
and a user page's fixed exits aren't linked (item 2 below).

**Lockstep's one difference, known**: IRIX's run with `SGI_JITEXACT` to
40 s ends with t8 0x6F in the translator and 0x46 in the interpreter.
The run stops right after `lbu $t8,0($a0)` at 0F738E94: the interpreter
keeps the load in flight (its delay slot), the block has written t8
already; the next instruction (`lbu $t5,0($s0)`) doesn't read t8. The
same on 12-09's build: a stop's artifact, not a bug.

## Why chains end; links through stubs (2026-12-13)

The dispatcher's turns counted by what ended the one before (mips_jit.h's
`JIT_T_*`; an exit's record carries why it isn't linked, `JIT_W_*`; the
console's `J` prints them on a second line, the host at its end and with
`SGI_JITLOG=<ms>`). The host's desktop with ten plays (the boot, the
login, `sfplay` every 10 s from 300 s, to 400 s; 3.5 MB):

| what ended the turn before | turns | |
|---|---|---|
| a linked exit: the chain's 64 clocks ran out | 8.87 M | 24% |
| a fixed exit with a load left in flight (a delay slot's) | 7.53 M | 20% |
| a fixed exit to another kuseg page (J/JAL 2.68 M, branches 0.85 M, the page's end 0.19 M) | 3.72 M | 10% |
| no block at the PC: interpreted to the next jump | 3.47 M | 9% |
| `jr k0; rfe` (a block-ending COP0 in a JR's slot) | 3.36 M | 9% |
| a block ended by its COP0 (Status, EntryHi, TLBR, RFE) | 3.08 M | 8% |
| a JR/JALR through the table: its time ran out / not in it | 1.25 / 2.50 M | 10% |
| one instruction interpreted (a delay slot, an interrupt), an exception, a linkable exit not linked yet | 3.31 M | 9% |
| all | 37.2 M | |

The cross-page exits this was meant for were a tenth; the loads left in
flight twice that, and the block after one read the load's register on
its first instruction 7 times in 7.5 M (the dispatcher interprets that
one).

**Both linked through stubs** (`jit_rv_stub()`): when the dispatcher
links such an exit it makes a stub at the arena's top and links the
exit's slot to it:

- **another kuseg page**: the stub's record holds the target's VA and
  physical page; `s_rxchk` looks the VA up in the TLB's recent lookups
  (as the JR table's routine does) and goes on while it maps there,
  valid, else out to the dispatcher at the VA (`xmiss`). Not kseg2's
  (no code there in IRIX, and none in the tests).
- **a load in flight**: the record holds the target's entry and that
  entry's first word when linked; `s_rflight` commits `m->ld_val` into
  `m->ld_reg`'s register while that word is still there and goes on to
  the entry either way. A dropped block's entry is a jump back to its
  pre-header, so a dropped target leaves the load in flight for the
  dispatcher: the rewritten code's first instruction reads the old value,
  as the interpreter's would. Committed in the exit's slot instead, that
  instruction would read the new one. A load in flight is linked only
  to a block whose first instruction doesn't read it.

A first try gave every kuseg block a checked entry instead (12 bytes):
3.8% more code, the boot's flushes earlier, and on the host a 14th flush
at the first play. A stub is made only for an exit that runs: ~1,100 an
arena (14,790 over the run's 13 flushes), 16-24 bytes each.

| the host's desktop, ten plays | before | through stubs |
|---|---|---|
| chains run | 31.82 M | 23.45 M |
| instructions a chain | 28.3 | 38.4 |
| the dispatcher's turns | 37.2 M | 28.9 M |
| ... the chain's time out / a stub's mapping missed | 8.87 M / - | 11.08 M / 0.17 M |
| RISC-V instructions run | 23.46 G | 23.16 G |
| flushes (all while booting) | 13 | 13 |

(`SGI_JITNOXLINK` builds the old way, to compare.)

jit_test: the user programs call the landing page by JAL too, half of
those in the ASID they meet, with ASID changes before forward jumps as
well; in programs whose ASID 5 page is invalid, a sequence that runs in
ASID 5 on odd passes, faults a load on that page (the handler goes on
past it, the lookup kept) and then JALs to the landing, linked on an
even pass in ASID 0; in the second half's programs across two pages, a J
from the first with a load in its slot to the second, whose target is
later overwritten with an instruction reading the load's register. Nine
plants fail cases: each check of `s_rxchk` (the mapping skipped, the
physical page, V, the key's page), a link that skips the stub, a commit
made after the target was dropped, none made, one that leaves the load
in flight too, a miss counting an instruction more. The JR table's ten
plants still fail cases (one now hangs the test instead). An earlier
form of the V plant passed: ASID 5 never outlived the jump that set it
until the sequence above. IRIX in lockstep as the interpreter (40 s,
1,016,597,939 instructions).

**The Tab5**: xdm's login up at the first look, 170.0 s after the reset
(`bootprof.py`'s 5 s slots, the panel looked at from 170 s on; the last
build 176.5 s, 170.0 s not yet). The
plays at the desktop: 158-253 ms of made-up sound a play, a mean of 207
over 26 (the last build's 180-279, a mean of 220 over 18). No flush in
the 36 plays after the login (the arena 2,942 of 3,562 KB after them);
one in the 13 minutes at rest that followed, whose busy stretches were
two bursts (13,500 translations in all): a longer session does fill the
arena (item 5 below). The first measurement of them seemed to
grow to 310-456 ms from the 17th play on: IRIX's Console had filled, and
each play's new prompt scrolled the window (the X server's copy, LG1's
frame copies: `memcpy` 3.6% of core 1); `clear` and the next ten were
158-230 ms. A play's measurement starts from a cleared Console and runs
fewer plays than the window has lines. `objectserver`'s burst at rest
(`jpoll.py`: `i` and `J` every second): 11.6 M instructions in 275,000
chains, 42 instructions a chain (~7 on the last build), 405,000 turns,
the machine at ~12% of real time in its busiest second as before, 2.3 s
of made-up sound.

## Longer chains where the wait check would find nothing (2026-12-13)

After the stubs the chains that ran out of their 64 clocks were the
dispatcher's largest reason left (11.1 M of the host's 28.9 M turns),
and 256 clocks everywhere took them to 2.8 M but the instructions up
10%: IRIX's idle loop spun up to 256 clocks before its check, at each
of ~500,000 entries. The 64 clocks are there for that loop alone, and
the wait check knows where it won't find one: blocks marked
`JIT_NO_WAIT` (no branch back to them) and the stretches it keeps quiet
(128 bytes of code where a check found no loop to pass, for 256 to
32,768 clocks, doubling while the checks there find none): a chain
that runs out of time there gets a check that answers "quiet" without
looking (3.6 M of the 11.1 M). Now a chain that starts at such a block
or in such a stretch (`mips_wait_quiet()`) runs up to 1,024 clocks
(`JIT_CHAIN_FAR`), the others 64 as before. sgi_host's
`SGI_JITCHAIN=<clocks>[:<far>]` sets both to compare.

The host's desktop (the stubs' 400 s: the boot, the login, ten plays):

| chains' clocks | instructions | turns out of time | turns | chains | RISC-V |
|---|---|---|---|---|---|
| 64 | 950.5 M | 11.08 M | 28.84 M | 23.45 M | 23.16 G |
| 256 everywhere | 1,047.8 M | 2.76 M | 19.44 M | | 24.06 G |
| 64; 256 at `JIT_NO_WAIT` blocks | 950.7 M | 7.18 M | 24.27 M | 18.87 M | 22.95 G |
| 64; 1,024 at them | 950.6 M | 5.42 M | 22.16 M | 16.76 M | 22.85 G |
| 128; 512 at them | 981.6 M | 3.72 M | 20.41 M | 15.02 M | 23.21 G |
| 64; 256 at them and quiet stretches | 951.9 M | 4.78 M | 21.76 M | 16.39 M | 22.86 G |
| **64; 1,024 at them and quiet stretches** | 951.0 M | 3.10 M | 19.79 M | 14.37 M | 22.86 G |
| 64; 4,096 at them and quiet stretches | 951.5 M | 2.66 M | 19.26 M | 13.87 M | 22.88 G |

The instructions stay where they were (a chain that runs into the idle
loop from such a stretch can spin up to 1,024 clocks: rare, as the
counts show); 128 clocks elsewhere already cost 3%. A third fewer turns
than at 64. The RISC-V instructions count only the translated code, not
the dispatcher's C: on the host its turns are what fell. The chains'
length doesn't change what runs, only when the dispatcher looks: the
exact runs (`SGI_JITEXACT`) end at the slice's end as before, jit_test
3000 and 1000 cases with no difference.

**The Tab5**: the boot from the reset ran the same instructions 3-4 s
sooner from ~100 s on (`bootprof.py`'s `i`: 554 M at 161 s instead of
165, 567 M at ~166.5 s instead of 170); xdm's login up at the first look,
165.0 s. Core 1 over the boot's first 160 s: the dispatcher
(`mips_jit_run`) 9.6% -> 6.9%, the shared routines 27.8% -> 29.9%, the
idle 19%. A play at the desktop (`J` before and after a series), the
turns 239,000 -> ~200,000, those out of time 92,000 -> 51,000, the
chains 205,000 -> 164,000. The made-up sound over 24 plays in two
series of twelve from a cleared Console: 154-220 ms and one 383, a mean
of 194 (186 without the 383), a median of 185 (the stubs build's 26:
158-253, a mean of 207, a median of 204). The twelve right after the
login were 190-770 ms: the arena was at 3,321 of 3,562 KB then (the
boot's last flush came late) and flushed among them. What's left of a
play's turns on the board: out of time 51,000, `jr k0; rfe` 43,000, a
block ended by its COP0 38,000, an instruction interpreted 29,000, JR
targets not in the table 17,000.

## COP0 without leaving the chain (2026-12-13)

After the longer chains, a block ended by its COP0 instruction was the
largest reason left on the board: on a play, 43,000 turns after `jr k0;
rfe` and 38,000 after other COP0 ends of 199,000. Counted on the host
by what each such instruction changed (a temporary classification in
the calls the blocks make, filed under the exit that followed; the
desktop's 400 s):

| COP0 exit | count | the dispatcher needed |
|---|---|---|
| MTC0 to Status in a block, only IEc/IM/the KU-IE stack changed or nothing | 2.34 M | no |
| MTC0 to Status in a JR's slot (`jr ra; mtc0 sr`: splx's return) | 1.70 M | no |
| `jr k0; rfe`, no interrupt due after (1.23 M to user mode, 0.43 M to kernel) | 1.66 M | no: on through the JR table in the new mode |
| MTC0 to EntryHi (in a block, 0.73 M; in a branch's slot, 0.12 M) | 0.85 M | no: the ASID into s6 again |
| TLBR | 6,800 | no (EntryHi from the entry: the ASID again) |
| MTC0 to Status that changed KUc, IsC or SwC, or left an interrupt due | 4,200 | yes |
| RFE with an interrupt due after | 650 | yes |

Now the blocks go on after them. What the chain holds from CP0 is taken
again after an instruction that may change it: the ASID into s6 after
MTC0 to EntryHi and TLBR, KUc into s7 after RFE. MTC0 to Status or Cause
calls `mips_jit_c0_sr()`, RFE `mips_jit_c0_op()`, which say whether the
dispatcher must take over (KUc, IsC or SwC changed: the routines' and
the dispatcher's assumptions; or an interrupt due, which the interpreter
takes before the next instruction): a side exit then (an out-of-line
stub as an exception's, to the next instruction with the clocks pending
added; in a JR's slot the JR's target, as before), else on. A JR with
MTC0 to Status or RFE in its slot goes on through the JR table when the
call allows (`s_rjr`, in the mode RFE left: s7 again first). RFE outside
a JR's slot still ends the block, and MTC0 to Status or RFE in another
branch's slot still leaves its exits unlinked (none seen). Cause is
checked too: its software bits can make an interrupt due (IRIX's soft
interrupts), which the translator had taken at the block's end.

| the host's desktop (400 s) | before | now |
|---|---|---|
| turns | 19.79 M | 13.99 M |
| ... after a COP0 (in a block / in a JR's slot) | 3.08 M / 3.36 M | 3,949 / 799 |
| ... JR targets not in the table | 2.50 M | 3.59 M |
| chains | 14.37 M | 8.62 M (106 instructions each, 64 before) |
| RISC-V instructions | 22.86 G | 22.64 G |

The JR table now also takes the exception returns: two thirds of them
hit (the 1.1 M more misses are the rest: an EPC is any instruction, so
the 1,024 entries are shared by many more targets; item 8).

jit_test: the handler takes interrupts (Cause's IP0 cleared, back to
EPC, which it adds into a word of memory: an interrupt taken a few
instructions late leaves everything else the same, so where it was
taken must show); kernel programs open interrupt windows (IP0 pending
half the time, IM0 and IEc on by MTC0 to Status or to Cause, whichever
comes second, then Status back), write Status in a JR's slot and RFE in
a JR's slot with IEp on (interrupts off before Cause there: a window
left open by an earlier pass took the interrupt at the Cause write, so
the JR's slot never had one due while the table had its target); a TLB
entry with ASID 5 that TLBR at Index 10 makes EntryHi's (all the others
had ASID 0: TLBR never changed the ASID). 160-210 of 3000 cases take
interrupts. Eleven plants fail cases: s6 not taken again after MTC0 to
EntryHi or after TLBR, s7 not after RFE, an interrupt due or a mode
change not said by `mips_jit_c0_sr()`, an interrupt not said after RFE,
a JR's slot's check ignored, a side exit without its clocks or one
instruction short, Cause not checked, no side exit in a block's body.
Two of them passed until the tests above, and one plant first changed
nothing (Cause's call swapped but still checked: the block tested a0,
still `m`). The earlier plants as before, but one: the JR table's
"RFE in the slot through the table" is the design now (its check is
the plant above). The ASID sequence of 2026-12-13 now has a branch
between its faulting load and its JAL: the handler's way back had
started a block at the JAL itself, never the one linked in ASID 0's
pass, so the V check's plant was caught in 0-3 cases a seed; now in
every seed tried. IRIX in lockstep with the interpreter (40 s,
1,016,597,939 instructions, the same final state).

**The Tab5**: xdm's login 162.0 s after the reset (not at 155 s), the
instructions 4-5 s ahead of the longer chains' build from ~140 s on;
the dispatcher 6.9% -> 5.2% of core 1 over the boot, whose idle and
disk waits (`ets_delay_us`) rose (19.4% -> 21.3%, 2.0% -> 6.2%: the
boot waits on the SD card more). A play: the turns 199,000 -> 116,000,
the chains 163,000 -> 82,000, the COP0 exits ~80, JR misses 17,000 ->
25,000. The made-up sound over 24 plays from a cleared Console (the
second and third series of twelve): 133-208 ms, a mean of 171, a median
of 169 (the longer chains' build: 154-220 and a 383, a mean of 194, a
median of 185). The first twelve after the login again met a flush
(the arena 3,159 of 3,562 KB at the login): 184-498 ms.

## Blocks for the caches isolated (2026-12-13)

A play's start on the Tab5, profiled again after the COP0 step (0.45-1.05
s after the command, its MIPS-bound phase): the shared routines 29.7%,
the blocks 19.3%, C's CPU paths 13.9% (`refill` 5.7%), the machine 10.5%
(waiting for the DSP 7.6%), the dispatcher 9.4%, `mips_step` 7.5%. Its
steps (one instruction interpreted a turn) were 26,000 a play. Counted
on the host by why (the desktop's 400 s): 1.90 M steps, 1.31 M with the
caches isolated or swapped (the blocks' loads and stores assume
neither), 0.42 M an interrupt's, 0.17 M a delay slot's. Nearly all of
the first are two loops of IRIX's kernel, 0x800020a8 (IsC) and
0x80002210 (IsC and SwC): eight `sw zero` an iteration over a cache's
lines, ~27,000 iterations of each over the run, two whole caches cleared
at the start of every other play (`SGI_JITLOG`'s counts every 20 ms of
machine time: such a start's two busiest 100 ms took ~50,000 turns,
30,800 of them steps; a start without one ~16,000). With SwC the
interpreter's fetches went through the D-cache, missing: `refill`.

Now such code runs in blocks of its own: translated with the caches
isolated or swapped (`jit_rv_block()`'s `iso`), their loads and stores
through the helpers (the interpreter's `load()` and `store()`, which
know the isolation and the swap), no JR table; recorded with bit 0 of
their physical address set, so the dispatcher finds them only in that
mode and the ordinary blocks only out of it; linked only to blocks found
in the same mode (a mode changes only at a side exit, never at a
linkable one: the check is a guard no test reaches); out at the MTC0
that ends the isolation (`mips_jit_c0_sr()`). Not in exact mode
(`SGI_JITEXACT`): with SwC the interpreter's fetches fill the D-cache,
which blocks don't, so its later loads' clocks differ; there the
dispatcher steps as before (`SGI_JITNOISO` does that always, to
compare). The host: the steps 1.90 -> 0.42 M, the turns 13.99 ->
12.56 M, calls into C 0.88 M more (the helpers), the instructions
951.2 -> 949.8 M.

jit_test: kernel programs run a loop of SW, SB and LW through kseg0 with
IsC on in the odd passes or the even ones (the same code in blocks of
both kinds, either first), the load at the word the byte store
invalidates when isolated. Plants fail cases: the stores inline, the
loads inline (only once the load met an invalidated word: a hit reads
the same isolated or not), the mode ignored in the lookup (only once
the ordinary blocks came first: blocks through the helpers are right in
either mode). The earlier plants as before (one's pattern updated). IRIX
in lockstep as before (exact mode steps).

`SGI_JITLOG` now stamps its lines with the machine's time (a turn of
sgi_host's loop can pass several intervals; it had fallen 270 s behind
by the end of a 352 s run).

**The Tab5**: the boot as before (xdm's login 155.6 s after the reset,
the instructions the COP0 build's to within a second: few flushes
then). A play (`J` over a series): the steps 26,300 -> 13,700 (the rest
the 10 s window's interrupts and delay slots). The made-up sound over
24 plays from a cleared Console: 134-208 ms, a mean of 165, a median of
165.5 (171 and 169). The profile of a play's start now ends its MIPS
phase at ~0.85-0.95 s instead of ~1.05 s (`mips_step` 0.7%, `refill`
under 0.5%; but the earlier profile had followed a flush, its plays
translating 500-4,200 blocks each against ~35 here, so part of its
interpreting was new code's), yet the made-up sound comes where it did,
~42 then ~115 ms in the 0.2 s slots ending 1.0 and 1.2 s after the
command. Core 0 over the same plays (0.3-1.9 s): 43-62% idle until 0.9
s, then 1-15% (the DSP56001's core: `interrupts` 11.4%, `jit_words`
7.1%, `jit_run` 5.6%, its blocks ~13%), core 1 waiting for it 70-83%:
the made-up sound is now where the DSP's work starts, on core 0.

## A play's made-up sound, counted on both cores (2026-12-14)

That last conclusion was wrong. A measurement build (`SGI_DSPPATH=1` in
idf.py's environment: esp32emu's `DSP56K_PATHSTAT`; the console's `J`
starts, then dumps, a snapshot every 100 ms from esp_timer's task) counts
the DSP's SSI frames by where they come and core 0's clocks in
`dsp56k_run()` by path, core 1's clocks waiting for the DSP at its syncs
(`ip12.c`'s `wait_clk`), the MIPS's instructions and clock, and the
speaker's made-up frames. Sliced by 0.2 s from the `sfplay` command
(eight plays, host and board times lined up to ±0.05 s; the console
itself answers up to 3 s late while core 0 is busy, so the snapshots
come from a timer, not from `J`):

| from the command | machine speed | DSP's share of core 0 | core 1 waiting for it | made-up ms |
|---|---|---|---|---|
| 0.0-0.8 s | 43-78% | 23-31% | 10-21% | ~2 |
| 0.8-1.0 s | 15% | 15% | 3% | ~130 |
| 1.0-1.2 s | 93% | 62% | 50% | ~70 |
| 1.2-2.0 s | 122-132% | 78-84% | 67-73% | ~20 |

The made-up sound is the machine time lost in the first 1.2 s (58% of
real time on average: ~500 ms) less the speaker's 300 ms lead. Most of
that is the MIPS's own (0.8-1.0 s: IRIX at ~2.9 M instructions a second,
the DSP idle, core 1 not waiting); core 1 waiting at its syncs is the
rest, ~1/3. The stretch the DSP limits (1.2-2.0 s, core 0 ~80%) runs
faster than real time and makes up almost nothing: it only refills the
lead. Core 0 being saturated there was true and beside the point.

Where the frames come (the host's four plays and the board's alike):
81-90% while hdsp.lod sits in its idle wait (`dsp56k_idle_until()`),
6-12% inside a block, 3-7% at a block's entry or outside blocks. An idle
frame cost ~1,430 P4 clocks: its two fast interrupts through
`interrupts()` (three arbitrations, a dozen checks a word) and
`dsp56k_run()`'s loop. esp32emu's `idle_frames()` now takes the idle
wait's frames one after another without the run's loop (the requests in
full once a frame, the SSI's flags between; hdsp.lod's vector forms by
their decoded code, their memory on mapped pages): ~1,110 clocks a
frame, `D`'s idle load 1,268 -> 862 a word (the plain build); core 0's
DSP share at rest 49 -> 46%, core 1's waits in the first 1.2 s 19.5 ->
15.5% of its time; the made-up sound the same (the measurement build's
plays 1-8: a mean of 237 ms in the first 1.2 s against 219, plays
varying 160-400 ms in both; the plain build's 24 from a cleared Console
in two series: medians 203 and 152 ms, 128-585, three over 350, last
round's 134-208 and 165.5). sgi_host's playback the same to the byte
(91,372,581 DSP instructions).

So the next lever for the made-up sound is the MIPS's burst at a play's
start, 0.8-1.0 s (IRIX starting `sfplay`), and core 1's waits at its
DSP syncs before it.

## A block's pages by base register (2026-12-15): tried, not kept (kept since 2026-12-16)

**The burst, on the Tab5** (the measurement build, eight plays: the 100
ms snapshots with core 1's profile from 0.62 s after the command, 1.6 s
at 20 kHz; the routines named from their addresses, read off the board
with OpenOCD: `s_rload`, `s_rstore`, ...): at 0.7-1.0 s the machine runs
at 10-18% of real time while the MIPS runs ~2.5 M instructions a second,
as it did before (0.1-0.6 s: ~2.4 M at 55-67%): IRIX stops idling there,
busy starting `sfplay`; the board isn't slower. Core 1 over that stretch:
the loads' and stores' routines 36.7% (LW 13.6, SW 13.1, LH 3.1), the
blocks' own code 22.3%, the CPU's C paths 15.5% (`refill` 3.6, the TLB in
C 2.9), the dispatcher 7.9%, translating 1.2%. By instruction: SW's
samples lie evenly over its ~60 instructions (~1% each; the TLB's recent
lookups ~24 of them, the byte swap 10, the RAM unit and code page 11);
LW's 35-40% on its D-cache refills' reads of the emulated RAM, ~15% on
its first two instructions (the call).

**What the burst runs** (sgi_host on the desktop image over the serial
console, `sfplay` typed at fixed times, every instruction's PC and word
logged over the window by a scratch copy of host_main.c; /unix's ECOFF
symbols): a play's start is ~1.0 M instructions in its first 100 ms of
machine time, then ~165,000 every 0.5 s (its reads); 46% of them loads and
stores: `ovbcopy` (bcopy's loop: 8 LW and 8 SW to 32 bytes) 25% of those,
`blkclr` (bzero's: 8 `sw zero`) 6%, the rest of the kernel 42%, `sfplay`
and its libraries 27%. Two thirds of them come after another load or
store through the same base register in the same straight run, the
register unchanged (79% in the half-second reads).

**What was built**: a block's loads, or its stores, through one base
register were a group, from its first until a COP0 instruction or
SWL/SWR; a group of two or more got one of eight slots in mips_t (before
`tlbc_key`, reached from s3; the site passed it in a3). The first access
called a routine that translated as before and wrote the slot (the VPN,
the physical address less the virtual one, for a store the bus's RAM's
host address less it, once the store was known to go there: cached, D,
RAM, no code on the page; uncached: the slot emptied); the later ones a
routine that compared their VPN with the slot's and used it (a load: the
D-cache's tag and data, a miss on to the refill; a store: the D-cache,
RAM, the last word), else went the first's way. The slow paths' calls
into C emptied every slot (C may change what they hold: a new memory
map's RAM), so a slot from another block or an earlier run was never
trusted. ~15 instructions instead of ~33 for a later user-mode LW, ~29
instead of ~59 for a later SW.

- **Exact**: jit_test 3000 + 1000 of 0 different (9,828 sites in groups,
  4,430 firsts); twelve plants, eleven caught: the VPN's compare left out
  (loads; stores: a crash), the slot's offsets wrong (both), a later
  store's D-cache, the alignment (both), a later load's miss not
  refilled, groups across COP0, and an uncached first not emptying its
  slot (loads and stores) once jit_test had a sequence for it: two
  accesses through r18, the ASID 5 in odd passes, an LWL through r18 (its
  lookup in C puts ASID 5's mapping in the TLB's recent lookups, else the
  first access misses there and the slow path empties the slots anyway),
  two more, the page ASID 5's uncached elsewhere (`tlb[11]`). The twelfth,
  the slot written before the code page's check, is equivalent: the
  store then goes the slow way, which empties it. IRIX in lockstep
  (`SGI_JITEXACT`, `SGI_FETCHHIT`, `SGI_NOWAIT`, LG1, `SGI_FAST`: the
  translator runs only without the trace hook) to 40 s: 1,018,462,919
  instructions, the interpreter's state.
- **The host** (the serial login with three plays to 175 s, sgi_host's
  `SGI_JITLOG` now with the instructions and rvsim's counts): 24.06 ->
  20.19 RISC-V instructions a MIPS instruction, each play's second
  24.1-25.0 -> 20.1-20.9; calls into C the same.
- **The Tab5, the burst** (the same eight plays): the MIPS ~2.5 M
  instructions a second there as before; the made-up sound over 0.7-1.2 s
  265 -> 242 ms, inside the plays' spread; SW's share 13.1 -> 11.0% and
  the blocks' own code 22.3 -> 25.2% (the PSRAM writes' wait moved, as
  SW's one store did on 12-10); the later accesses' routines a quarter
  (SW) to two fifths (LW) of their samples on their first two
  instructions, the call; the instruction after a routine's return
  (ra + 8, past the record) 11% of the blocks' samples, ~1.6 times its
  share of their instructions.
- **The Tab5, the boot** (the plain builds, each from a clean halt, xdm's
  login found by the panel's pixels, checks ~8 s apart): Start to the
  login 163.6-171.8 s before, 160.0-167.8 s with it; 5% more code a block
  (3,114 KB for 17,655 blocks against 2,891 KB for 17,230).

**So**: ~144 P4 clocks a MIPS instruction in the burst for 20-25 RISC-V
instructions, 6-7 clocks each: the time is the memory's (PSRAM: the
emulated RAM, the D-cache model's arrays, the arena's code through the
L2 they share), not the instructions', and a sixth fewer instructions
moved neither the burst nor the boot beyond the measurement's grain.
Reverted; jit_test keeps the sequence, sgi_host the counts in
`SGI_JITLOG`. Before cutting instructions again, count where the clocks
go in the memory: the code's fetches (L1 and L2 misses), the emulated
RAM's streams through the L2 the code needs too, the D-cache model's
arrays. (Taken back on 2026-12-16 over the caches' words side by side,
and measured with 16 plays a boot: kept, "A block's pages by base
register, again".)

## Where the burst's clocks go (2026-12-16)

The measurement build (`SGI_DSPPATH=1`) now also reads the P4's cache
counters (soc/cache_reg.h: L1 ICache0 and ICache1, the L1 DCache's buses
0 and 1, the L2's four, each read and cleared every 100 ms: they stop at
0xFFFFFFFF, they don't wrap) and core 1's `minstret` and `cycle` at its
DSP syncs (`DSPPM` lines), and its console's `Q` (before Start) times a
chain of loads on core 1 through 64-byte lines in random order:

| where the line is | clocks a load |
|---|---|
| the L1 (8, 48 KB) | 3.0 |
| the L2 (128, 256 KB) | 11.0-11.5 |
| PSRAM (512 KB) | 207-233 (a store ~215-294: the line read first) |

The same runs read the counters: core 1's loads count on the DCache's
bus 1 and its fetches on ICache1; an access's "miss" counter grows by
the clocks it waits (8 a load at 128 KB, ~203 at 512 KB, ~98% of the
run's clocks), its "rd" counter by the lines read from the next level.

**The burst** (0.7-1.0 s after the command, eight plays; the machine at
14% of real time, 2.65 M MIPS instructions a second), core 1's 360 M
clocks a second:

| | clocks a second | share | a MIPS instruction |
|---|---|---|---|
| fetches waiting (ICache1's "miss") | 78 M | 22% | 0.68 lines read from the L2, 0.09 of them from PSRAM |
| data waiting (bus 1's "miss") | 89 M | 25% | 0.94 lines read, 0.09 from PSRAM; 0.71 written back |
| ... of all that, the L2 waiting on PSRAM | 53 M | 15% | |
| ... the L1's misses the L2 served | 114 M | 32% | ~25-30 clocks each (11 at rest: both cores and the display share it) |
| instructions (140 M a second, 0.39 a clock) | ~193 M | 54% | ~53 RISC-V instructions |

So: (1) the misses the L2 serves cost twice what PSRAM does; (2) core 1
reads a data line into its L1 for every MIPS instruction, two for each of
its loads and stores (0.46 a MIPS instruction), though most of those
touch a word next to the last one: the emulated D-cache's tag and data
arrays (32 KB each, two lines for one access) are as large as the P4's
whole L1 DCache (64 KB, both cores'); (3) ~53 RISC-V instructions a MIPS
instruction on core 1, of which the translated code and its routines
are ~20-25 (the host's count): the rest is C (the dispatcher, the
interpreter, the C helpers, the DSP syncs). Samples don't gather on a
line's first instruction (4.5-7%, 6.25% even): the fetch waits aren't
visible that way. At rest (the desktop idle, 92% of real time) the same
counts a MIPS instruction: 0.92 fetch lines, 0.60 data lines.

What could pay, by these counts: the emulated D-cache's tag and data
side by side (one line an access instead of two; or smaller tags); the C
side's instructions (where its ~30 a MIPS instruction go); the code's
fetches (a block's hot path dense, its exits and stubs apart).

## The caches' words side by side (2026-12-16)

Each word of the emulated caches now keeps its tag and its data next to
each other (mips.h's `mips_cword_t`, `mips_cache_t.w`), not in two
arrays 32 KB apart: an access reads one P4 line instead of two. The
interpreter, the wait check and the translator's routines changed with
it: s4 points at the D-cache's words, a word's offset is `(pa << 1) &
s8` (s8 the mask << 3), its data at 4 from its tag (s5, the data's
distance, is free); a hit runs as many RISC-V instructions as before
(a shift more, an add less). The Tab5 allocates the caches aligned to
the cache line (`internal_first()`, 64 bytes). Exact: jit_test 3000 and
1000 (arena 8 MB) without a difference; seven bugs planted in the new
code (the mask's scale, a byte store's lane and offset, the refill's
stride and tags, SW's and a load's data offset), each caught in the
first two programs; IRIX in lockstep to 40 s (`SGI_JITEXACT`,
`SGI_FETCHHIT`, `SGI_NOWAIT` against the interpreter): 1,018,462,919
instructions, 260,370 exceptions, as before the change.

On the Tab5 (the measurement build's counters):

| | old | new |
|---|---|---|
| a play's burst (0.7-1.0 s, eight plays): data lines read into the L1 a MIPS instruction | 0.94 | 0.18 |
| ... written back | 0.71 | 0.07 |
| ... clocks waiting on data a MIPS instruction | 33.5 | 22.8 |
| ... core 1's instructions a clock | 0.39 | 0.44 |
| ... MIPS instructions a second | 2.65 M | 2.55 M |
| a csh loop (`while ($i < 400)`, `@ i++`: 39.8 M instructions, three runs a boot): real time lost to machine time | 7.14-7.25 s | 5.90-6.27 s (two boots) |
| ... MIPS instructions a second while busy | 3.42-3.65 M | 4.01-4.18 M |
| ... data lines a MIPS instruction | 0.59-0.60 | 0.10 |
| `repeat 20 /bin/true` (15 M instructions: exec, the kernel): real time lost, the steady runs | 1.81-1.83 s | 1.45-1.52 s |
| Start to xdm's login (the plain build) | 163.6-171.8 s (2026-12-15) | 145.9-153.4, 148.6-156.7, 153.0-160.4 s |

So the CPU's own work is 15-20% faster where it is the CPU's alone,
and the boot ~15 s shorter. A play's start too, once enough plays were
compared: three boots (old, new, old), 16 profiled plays each, the
medians of plays 2-16 (the first after the login apart):

| | old (A) | new | old (C) |
|---|---|---|---|
| made-up sound a play | 201 ms | 144 ms | 218 ms |
| real time lost in the first 1.5 s | 348 ms | 286 ms | 433 ms |
| the burst (0.7-1.0 s): MIPS instructions a second | 2.71 M | 3.16 M | 2.69 M |
| ... core 1's RISC-V instructions a MIPS instruction | 52.9 | 52.2 | 51.3 |
| core 1 in the translated code, ms a million MIPS instructions | 70 | 57 | 71 |
| ... in the shared routines | 118 | 110 | 122 |
| ... in the CPU's other C | 28 | 23 | 30 |

The new build's plays made up 102-176 ms but two (255, 462); the old
builds' 158-288 ms but four (315-618). The first comparison, eight
plays a build on two boots, had said the burst's rate was the same and
core 1 ran ~16% more RISC-V instructions a MIPS instruction: one slow
play (815 ms lost) and a spread of ~100 ms a play over eight. Not the
DSP either way: the machine's own counts of core 1's waits at its DSP
syncs (`DSPPW`) are 1-6% of the burst in both builds (a profile of the
burst's slow slices had put 12% in `dsp_join_from()`: its samples are
lined up with the snapshots by console times, up to 0.2 s off, and took
in the catch-up after the burst, where core 1 waits for the DSP ~50%).

**The DSP's syncs over a play's start** (the same counts): before the
burst (0.1-0.6 s, the machine at ~65%) core 1 waits 11-15% at the
periodic syncs and 2.5-3% at those IRIX's accesses force, while core
0 is 48-68% idle (its profile over six plays): the DSP isn't short of
time there. At rest every periodic sync waits (~10,800 in a play's 11
s, ~10,000 spins, ~0.3 ms, each; the accesses' ~2,700 about as long):
whenever IRIX idles, the wait-loop skip reaches the next sync at once
and the DSP's run of the emulated millisecond (~0.46 ms of core 0 at
rest) sets the machine's pace, about twice real time. So the waits
before the burst are those idle moments passing at the DSP's pace
(2026-12-14's ~1/3 of the made-up sound); only a faster DSP emulation
shortens them, not the handover.

## The code's fetches, simulated (2026-12-16)

After the caches' words went side by side, core 1's biggest wait in a
play's burst is its code: 23% of its clocks, 0.66 lines read from the
L2 a MIPS instruction (1.9 M a second, ~42 clocks each). The hot C
(the interpreter, the dispatcher, the bus, the DSP's sync, `memcpy`) is
in internal RAM; the lines from the L2 are the arena's (blocks and
routines in PSRAM) and whatever C runs from flash. How much the arena
alone explains, and what smaller code would save: a scratch copy of
rvsim with an L1 instruction cache simulated over the arena's fetches
(64-byte lines, 4 ways, LRU), sgi_host's serial login and three plays
(SGI_FAST, the same run four times):

| simulated cache | misses a MIPS instruction (0-1.5 s of a play) | the routines' share |
|---|---|---|
| 16 KB, the code as it is | 0.25-0.26 | 7% |
| 16 KB, the code 30% smaller (addresses scaled) | 0.17 | 5% |
| 16 KB, the code 50% smaller | 0.11 | 4% |
| 8 KB (the C taking half) | 0.31 | 13% |

(3.6 line changes a MIPS instruction; the same at rest.) The arena's code
is less than half of the board's 0.66; a third off its size (compressed
instructions, registers kept in a block) would save ~0.1 line a MIPS
instruction, ~3% of core 1 in the burst: not the lever it looked like.
The rest of the fetch misses are the C's, and the instructions behind
them (~30 of core 1's ~50 RISC-V instructions a MIPS instruction run
outside the translated code).

## A block's pages by base register, again (2026-12-16): kept

The change of 2026-12-15 (above, as built then) applied again over the
caches' words side by side (its D-cache code there: `emit_dword()`, the
data at 4), `SGI_JITNOMEMO` in sgi_host to compare. Exact: jit_test
3000 and 1000; two of the old plants again (a later load without the
VPN's compare, a first load's slot offset wrong: caught at cases 12 and
22); IRIX in lockstep to 40 s, 1,018,462,919 instructions as before.

On the Tab5, three boots (with it, without, with), the measurement
build, 16 plays each and then the CPU-bound loads:

| | with (A) | without | with (C) |
|---|---|---|---|
| made-up sound a play (median of plays 2-16) | 103 ms | 141 ms | 109 ms |
| real time lost in the first 1.5 s | 238 ms | 295 ms | 203 ms |
| the burst: MIPS instructions a second | 3.24 M | 3.10 M | 3.31 M |
| ... core 1's RISC-V instructions a MIPS instruction | 48.1 | 52.6 | 47.3 |
| core 1 in the blocks and routines, ms a million MIPS instructions | 152 | 168 | 154 |
| the csh loop: real time lost (three runs) | 5.71-6.12 s | 6.02-6.20 s | 5.75-6.02 s |
| ... core 1's RISC-V instructions a MIPS instruction | 35.5-38.9 | 39.5-40.3 | 35.1-36.0 |

The plays with it made up 73-130 ms but four (144-1,105), without
109-182 ms but three (225-802); the run without matched the morning's
(141 against 144 ms). Core 1 in the blocks and routines together 168 ->
152-154 ms a million MIPS instructions (-9%); the routines alone, counted
over their whole extent (the new ones reach ~0x2400 past the old range's
end: by the samples' addresses), ~82,900 -> ~73,400 samples (-11%), not the
half a profile named by the old build's routine offsets showed. So the
instructions did count once the D-cache model's data lines were gone,
and the first trial's eight plays (and one boot) couldn't have shown a
gain this size. The boot (the plain build, one
boot): xdm's login 149.2-156.7 s after Start, within the caches'
change's 146-160 s.

**Where a play's lost time is now** (the medians of each 0.1 s slice's
lost time, plays 2-16 of two boots a build):

| | 0-0.6 s | 0.6-1.1 s (the burst) |
|---|---|---|
| the old layout | 171 ms | 362 ms |
| the caches' words side by side | 170 ms | 275 ms |
| ... and the pages by base register | 155 ms | 213 ms |

The two changes took 40% off the burst and little off the stretch
before it, now nearly as large. There the MIPS runs 2.73 M instructions
a second (2.43 before: +12%) but the machine only 64-73% of real time
(61-66%): ~87% of it busy, ~13% IRIX's idle moments, which pass at the
DSP's pace (core 1 spinning at the periodic syncs, ~2.2x real time;
core 0 half idle, its DSP ~0.46 ms of a core an emulated millisecond at
rest). A DSP twice as fast at rest would take ~40 ms more off a play
there; the MIPS, ~10% of that stretch's loss for each 10% of its speed.
Core 1's own split over the burst (30 plays): the shared routines 41%
of its MIPS work (loads 11% of core 1: LW's ungrouped path 7.7%; stores
10.6%: SW's later ones 4.6%, first 3.3%, plain 2.7%; a block's end 2.4%,
a JR's 1.7%), the blocks' own code 26%, the dispatcher 9%, the CPU's
other C 9% (the TLB in C ~3%, `refill` 1.7%, the helpers' loads and
stores 1.4%), the interpreter 3%.

## What the RISC-V instructions are (2026-12-16)

Before keeping MIPS registers in RISC-V registers within a block (item 3
below), the host counted what that would take away: a scratch rvsim
counting the blocks' and the routines' instructions, the blocks' loads
and stores of `mips_t`'s registers (s0, offsets 0-127), and a register
cache that lives across calls into the loads' and stores' routines and
is emptied at any other jump or call (sgi_host's serial login and three
plays to 175 s, the build with the pages by base register):

| a MIPS instruction | the boot | the plays (0-1.5 s) |
|---|---|---|
| RISC-V instructions in the blocks' own code | 4.49 | 4.47 |
| ... in the shared routines | 15.99 | 16.17 |
| the blocks' loads / stores of m->r[] | 0.97 / 0.53 | 0.97 / 0.52 |
| ... with the register cache | 0.40 / 0.50 | 0.39 / 0.49 |

So a register cache would take ~0.6 of ~20.5 RISC-V instructions a
MIPS instruction away (3%): not item 3's promise; not built. The
routines run three quarters of them (the whole run, by routine and
word):

| routine | RISC-V a MIPS instruction | calls a MIPS instruction | a call |
|---|---|---|---|
| LW (not grouped; its refills) | 3.29 | 0.076 | 43.0 |
| SW, a group's later one | 2.90 | 0.100 | 28.9 |
| SW, a group's first | 1.72 | 0.025 | 69.1 |
| SW (not grouped) | 1.48 | 0.025 | 59.6 |
| a block's end | 1.10 | 0.158 | 7.0 |
| LW, later / first | 1.05 / 0.86 | 0.067 / 0.027 | 15.7 / 31.7 |
| a JR's end | 0.84 | 0.028 | 29.7 |
| LBU | 0.70 | 0.019 | 37.7 |
| the prologue and exit | 0.48 | 0.009 | 51.0 |

15% of LW's calls refill the D-cache from RAM: 77 instructions, eight
words each byte-swapped (the emulated RAM's big-endian bytes into the
model's host-order words: nine instructions a word without Zbb, which
the P4 lacks: `-march=rv32imafc_zicsr_zifencei_xesppie`); every SW
swaps its word too (10 of a later one's 29). The swaps come to ~2.5
RISC-V instructions a MIPS instruction, ~12% (and the C's own byte
assembly in `refill()` and the bus besides): the emulated RAM in
host-order words would take them away, a change of the machine's RAM
everywhere (the bus, HPC1.5's DMA, the wait check, the refills, the
routines, the tests). Done the same day ("The emulated RAM in host-order
words").

## The emulated RAM in host-order words (2026-12-16): kept

The bus's `ram` (mips.h) and the IP12's banks now hold host-order words:
the word at an aligned address is its value, the byte at pa the host's
byte pa ^ 3, the halfword pa ^ 2 (a little-endian host; ip12.c refuses
another at compile time). ip12.c's bus reads, writes, fetches and peeks
go through `ram_get()`/`ram_put()`, its DMA (HPC1.5's SCSI, Ethernet and
DSP channels, byte streams in the MIPS's order) through
`ram_copy_in()`/`ram_copy_out()`, `ip12_peek_phys()` reads pa ^ 3;
mips.c's refills and the wait check's reads take a word as it is; the
translator's SW is one store, SB and SH one at pa ^ 3 or ^ 2, a refill
copies its words, an uncached LW one load (`emit_bswap()` is gone);
jit_test's and the shim's RAM the same (programs.py and diff.py through
`shim_mem_read()`/`shim_mem_write()`).

Exact: the CPU's tests (programs.py, diff.py, jit_test 3000 and 1000);
six bugs planted in the new lanes and copies (SB's and SH's lane, an
uncached LBU's and LH's, a refill's words shifted, the interpreter's
refill swapped), each caught in jit_test's first cases; the machine's
tests (machine_test's bank check read the banks as big-endian: it reads
host-order words now). sgi_host: IRIX to 40 s in lockstep as before
(1,018,462,919); the interpreter alone through the serial login and
three plays to 175 s, the old build and the new: 1,733,792,144
instructions both, the same output; the translator in exact mode
against the interpreter over the same 175 s: 5,134,182,727 both. (The
translated run at full speed went 3,841 M -> 2,730 M instructions,
IRIX idling more: the arena's layout moved where chains end; the two
checks above say it's timing.) The host's RISC-V instructions a MIPS
instruction in that run: 17.9 (20.2 before).

On the Tab5 (three boots: new, old, new; 16 plays each, then the loads):

| | new (A) | old | new (C) |
|---|---|---|---|
| made-up sound a play (median of plays 2-16) | 85 ms | 98 ms | 80 ms |
| real time lost in the first 1.5 s | 186 ms | 222 ms | 194 ms |
| core 1 in the routines, ms a million MIPS instructions | 88 | 95 | 89 |
| the csh loop: real time lost (three runs) | 5.54-5.77 s | 5.97-6.12 s | 5.60-5.98 s |
| ... core 1's RISC-V instructions a MIPS instruction | 33.2-33.8 | 35.9-37.3 | 34.0-36.6 |

The plays with it made up 46-141 ms but two (524, 1,276), without 74-157
ms; the burst's MIPS rate came out mixed (3.07 and 3.35 M against 3.31),
the plays' spread. About 5% on the CPU's own work and ~15% less made-up
sound: smaller than the host's ~11% fewer instructions, the routines'
other costs (the TLB's lookup, the D-cache, PSRAM's writes) staying.
The boot (the plain build, one boot): xdm's login 152.9-160.0 s after
Start, within the 146-160 s before.

## The dispatcher's turns; the JR table 4,096 entries (2026-12-16)

Core 1 over a csh loop on the Tab5 (the plain build with the RAM's
host-order words, `while ($i < 1000)`, three profiles of 1.6 s, the
routines named by the live build's addresses read with OpenOCD): the
blocks 32.8%, the routines 41.5% (LW 8.2, SW's later 4.6, plain 4.4,
first 3.6, a block's end 5.7, a JR's end 3.5, the stubs 1.9, the
prologue and exit 1.2), the dispatcher 9.1%, the TLB in C 6.3%
(`peek_translate` 2.3, `tlb_search` 2.3, `tlb_translate` 1.7). The
dispatcher's turns by reason over the loop (`J` before and after):
13.0 per 1,000 MIPS instructions, JR targets missed 6.6 (half), the
chain's time 2.9, a stub's page not in the TLB's recent lookups 1.9,
an instruction interpreted 1.4, unlinked 0.8.

The JR table was 1,024 entries indexed by the target's bits 2-11 (the
page offset). sgi_host's serial login and plays to 175 s, the turns
and JR misses per 1,000 MIPS instructions:

| | turns | JR misses |
|---|---|---|
| 1,024 entries | 14.4 | 4.5 |
| 1,024, the index xor bits 12-21 | 14.6 | 4.6 |
| 4,096 entries | 13.1 | 2.6 |
| 4,096, the index hashed | 12.7 | 2.6 |
| 1,024, chains from quiet code 4,096 clocks (`SGI_JITCHAIN=64:4096`) | 14.3 | 4.6 |

Kept: 4,096 entries (48 KB more of the arena), the plain index. The
hash's first version made JR misses five times worse while jit_test
passed (a miss only costs a turn): the generated code's shifts carried
the shifted copy's bits 10-11 into the entry's offset, which the C
macro's `>> 2` dropped; a test of the emitted instructions against the
macro over random addresses found it at once (and with it fixed, the
hash took nothing away). On the Tab5 over the csh loop: turns 13.0 ->
10.4 per 1,000, JR misses 6.6 -> 4.9; the loop lost 5.43-5.66 s
(5.54-5.98 on the previous build's two boots, earlier the same day);
xdm's login 146.3-153.0 s after Start.

What's left of the JR misses (the host's run, each classified by the
dispatcher as the routine saw it): no block at the target yet 40%, the
table's entry another target's 39%, the target's page not in the TLB's
recent lookups 21%. A turn is ~400-600 P4 clocks: all JR misses are ~3
clocks of a CPU-bound MIPS instruction's ~110 on the board.

## The DSP on core 0 by path; the idle frames' vectors worked out once (2026-12-16)

The measurement build (`SGI_DSPPATH=1`) counts core 0's side of the
handover too now (`DSPPH` lines: the runs posted, the CPU's waits for
them at the periodic sync and at its accesses, `ip12_dsp_work()`'s runs
on core 0 with their P4 clocks and instructions retired, the DSP task's
wakes from its block). IRIX at the desktop for 29 s, then six plays (a
seventh met `objectserver`: left out), the DSP's P4 time on core 0 per
emulated millisecond by path:

| | at rest | a play's 0-0.6 s | steady playback (3-10 s) |
|---|---|---|---|
| the idle wait's frames (`idle_frames()`) | 221.5 us (42%) | 131.9 (31%) | 117.3 (24%) |
| blocks | 106.5 | 115.1 (27%) | 138.0 |
| words outside blocks | 73.6 | 76.1 (18%) | 92.4 |
| other interrupts | 55.4 | 47.0 (11%) | 53.4 |
| the dispatcher | 42.1 | 37.9 (9%) | 50.5 |
| the run's loop, the frame callback, step() | 13.6 | 10.0 | 15.3 |
| outside `dsp56k_run()` (the DMA, the handover) | 9.0 | 7.2 | 12.6 |
| all (share of core 0) | 522 us (51%) | 425 (31%) | 480 (48%) |

The handover is cheap: ~0.93 runs posted an emulated ms, ~1.03 runs on
core 0, the task woken ~140 times a second, 2% of the DSP's time
outside its run; it was left alone. Core 0 ran at an IPC of 0.67 at
rest (0.53 at a play's start), its L1 instruction misses 18% of its
clocks at rest. Frames: 83 an emulated ms at rest, 44 while playing
(22.05 kHz), 89-90% of them at the idle wait, ~1,085 P4 clocks each at
rest and ~1,200 at a play's start. In a play's first 0.6 s core 1
waits at its DSP syncs 17% of real time (the machine at 73% of real
time): a DSP twice as fast there would take ~50 ms off a play, ~half
those waits.

The idle frame's cost: `D`'s idle load (the plain build) ran 182
RISC-V instructions a DSP instruction, ~730 a frame, ~850 P4 clocks a
word; sampled by line, the two fast interrupts 65% of it, the requests
12%, the frame callback's chain 14%, the wait's tail 7%, spread evenly
with no hot spot. esp32emu's `idle_frames()` now works each vector's
two words out once a call (`idle_vec_t`: the page, the words, the
level, the fields; checked against the words at each interrupt, made
again when they differ, dropped when the levels change), with the
SSI's data register by its own code and the second word by its form:
exact (esp32emu's tests, runcheck's 5,000 programs both ways, eight
plants caught once runcheck had cases for a vector rewriting itself and
a second word storing or loading its own Rn; sgi_host's IRIX playback
old against new, three plays over 182 s: the same WAV to the byte, the
same MIPS and DSP instruction counts). On the Tab5: `D` 182 -> 170
instructions a DSP instruction (two flashes each), an idle frame 1,085
-> 1,018 P4 clocks at rest and 1,201 -> 1,142 at a play's start, the
DSP 522 -> 496 us an emulated ms at rest (core 0 51 -> 48%) and 425 ->
418 at a play's start: ~2% of the DSP's time there, within the plays'
spread (a play's made-up sound 132, 130, 101, 116, 63, 73 ms before;
64, 45, 61, 62, 45 after, and a 765 ms one most likely `objectserver`).

What's left for the DSP: the idle frame rewritten whole (the state in
locals, the requests' look and the callback trimmed: ~300 instructions
a frame instead of ~680, an estimated 15-20 ms a play, core 0 at rest
~51 -> ~40%); hdsp.lod's own code in the translator (bus accesses from
blocks: the words outside blocks, 18%; blocks across JSR, RTS and Jcc:
the dispatcher, 9%). The MIPS's own work is still the larger part of a
play's made-up sound.

## Where it stands (2026-12-13; item 1 2026-12-15 and 2026-12-16)

**Done**, each exact against the interpreter (jit_test; IRIX in lockstep
with `SGI_JITEXACT`):

| step | date | what it did |
|---|---|---|
| The wait-loop skip (`mips_wait.c`) | 12-06 | IRIX's idle loop passes a slice without the CPU: the boot to the desktop 7765 M -> 864 M instructions |
| Stage 1: blocks into RISC-V | 12-06 | the integer instructions, loads and stores through C; no faster on the Tab5 alone |
| The TLB's recent lookups | 12-07 | a direct-mapped table before the 64-entry scan (23% of the board's core 1 before) |
| Blocks linked | 12-07 | 4.5 -> 17.9 instructions a dispatch |
| Loads inline | 12-07 | the TLB's table and the D-cache's tag in shared routines: calls into C 0.30 -> 0.14 a MIPS instruction |
| Stores inline | 12-07 | into the bus's RAM through the D-cache: 0.139 -> 0.028 |
| The wait check backing off | 12-08 | the PROM's halt loop 36% -> 57% of real time on the Tab5 |
| Uncached stores inline | 12-09 | the PROM's 16 MB clear after its chime 2.4 s -> 0.3-0.6 s on the Tab5 |
| Room for IRIX's working set | 12-09 | ~150 bytes a block, 16,384 blocks: half the flushes |
| COP0 in kernel code | 12-09 | the UTLB refill and the interrupt levels in blocks: 89.6% -> 96.9% of the instructions on the Tab5 |
| JR/JALR through a table | 12-09 | kernel and user targets checked by the code itself: a third fewer dispatches (17.6 -> 27.0 instructions a chain on the Tab5), no measurable change in its boot or plays |
| The wait check's reads | 12-09 | a page translated once a check, RAM read inline, 256 quiet stretches: the check ~9% -> 4.5% of the Tab5's core 1 while booting, the login ~10 s sooner |
| The D-cache's refills and uncached loads inline | 12-10 | a load's miss in RAM refilled by its routine, kseg1's and uncached pages' RAM read there: calls into C 21.4 -> 13.4 M by the host's 150 s, ~5% of the Tab5's core 1 out of C, its login ~200 s, a play's start within its spread |
| Code syncs through the L1 caches only | 12-10 | the new code's first run from the L2, not PSRAM: critical sections 7.1% -> 3.9% of core 1 over a play's start, xdm's login 199 -> 187 s |
| The arena 2.56 MB | 12-10 | the DSP translator's room and the blocks' records smaller: a flush in 1 of 16 plays instead of every one, a play's made-up sound ~0.3 s instead of 0.64-0.94 |
| The TLB's entries by VPN | 12-10 | a search looks at its VPN's entries only: the TLB's scans in C ~6% -> 2.4% of a play's start on the Tab5 |
| No wait check where one found no loop | 12-10 | checks only after a chain that ran out of time, and not again at a block that had none: `mips_wait_check()` 5.7% -> 1.1%, the made-up sound ~0.2-0.24 s a play |
| SW in one store | 12-10 | the same time (the PSRAM write's wait moved into the blocks' code) |
| LG1's copies smaller, the arena 3.5 MB | 12-10 | the copies' pop-up planes packed (3.1 -> 1.9 MB of PSRAM) |
| The heat counters cleared | 12-10 | 4x fewer translations; no flush in 20 plays on the Tab5, the arena 2.9 of 3.5 MB after them |
| Links through stubs | 12-13 | exits to another kuseg page and those leaving a load in flight linked, checked by a stub at each pass: the host's turns 37.2 -> 28.9 M, 28.3 -> 38.4 instructions a chain; `objectserver`'s burst ~7 -> 42 a chain; the Tab5's login ~6 s sooner |
| Longer chains where no wait is found | 12-13 | 1,024 clocks instead of 64 from a block or stretch where the wait check would find no loop: the host's turns 28.9 -> 19.8 M, the instructions the same; the Tab5's dispatcher 9.6% -> 6.9% of the boot, a play's made-up sound a mean of 194 ms (207) |
| COP0 without leaving the chain | 12-13 | MTC0 to Status, Cause and EntryHi, TLBR and `jr k0; rfe` go on in the chain (the ASID and KUc taken again; out only for a mode, the caches or an interrupt due): the host's turns 19.8 -> 14.0 M; a play's on the Tab5 199,000 -> 116,000, its made-up sound a mean of 171 ms (194); the dispatcher 5.2% of the boot |
| Blocks for the caches isolated | 12-13 | IRIX's cache clears (IsC, SwC) in blocks of their own, loads and stores through the helpers: the host's steps 1.90 -> 0.42 M; a play's on the Tab5 26,300 -> 13,700, its made-up sound a mean of 165 ms (171) |
| The DSP's idle frames (esp32emu) | 12-14 | counted on both cores: a play's made-up sound is the first 1.2 s's lost time, mostly the MIPS's; 81-90% of the SSI's frames come to hdsp.lod's idle wait, now taken there one after another (`idle_frames()`): ~1,430 -> ~1,110 P4 clocks a frame, core 0's DSP share at rest 49 -> 46%, the made-up sound the same |
| The caches' words side by side | 12-16 | a tag and its data in one P4 line: data lines read into the L1 0.94 -> 0.18 a MIPS instruction at a play's start, 0.60 -> 0.10 in a csh loop; CPU-bound loads on the Tab5 15-20% faster (the loop 3.5 -> 4.1 M instructions a second), xdm's login ~150 s after Start; a play's burst 2.7 -> 3.16 M instructions a second, its made-up sound a median of 201-218 -> 144 ms (16 plays a boot, old-new-old) |
| A block's pages by base register (again) | 12-16 | a block's later loads and stores through one register use its first's page: core 1 in the blocks and routines 9% less, a play's burst 3.10 -> 3.24-3.31 M instructions a second, its made-up sound a median of 141 -> 103-109 ms |
| The emulated RAM in host-order words | 12-16 | no byte swap in the loads' and stores' routines or the refills: the host's RISC-V instructions 20.2 -> 17.9 a MIPS instruction; on the Tab5 a csh loop ~5% faster, a play's made-up sound a median of 98 -> 80-85 ms |
| The JR table 4,096 entries | 12-16 | the dispatcher's turns in a csh loop on the Tab5 13.0 -> 10.4 per 1,000 MIPS instructions, the loop ~3% faster |
| The idle frames' vectors worked out once (esp32emu) | 12-16 | core 0 counted by path (the handover cheap; frames 42% of the DSP at rest, 31% at a play's start); `D` 182 -> 170 RISC-V instructions a DSP instruction, core 0's DSP share at rest 51 -> 48%, a play's start ~2% of the DSP |

The Tab5, from Start to xdm's login: ~20 min with the interpreter alone
(12-06), ~5 min (12-08), ~146-160 s now (~156-172 s before the caches'
words went side by side, ~165 s before COP0 went on in the chain, ~170 s before the longer chains, ~176 s before the stubs, 261 s before the room and COP0 steps,
215 s before the wait check's reads, ~205 s before the refills, ~199 s
before the syncs, 187 s before the TLB's index, 182 s before the arena's
3.5 MB; the JR table changed nothing there). A `sfplay`'s start: the
speaker's made-up sound a median of ~0.08 s a play (2026-12-16, 16 plays
a boot: ~0.10 s before the RAM's host-order words, ~0.14 s with the
caches' words side by side alone, ~0.20-0.22 s before them), ~0.18-0.28 s with no flush in twenty plays before that
(~0.26-0.34 s at 2.56 MB, ~0.5-0.75 s with the 2 MB arena before it
filled, 0.64-0.94 s once it flushed every play; the 300 ms lead; a lead
of up to 600 ms took off ~0.1 s on average, less than the plays vary),
save a play that meets IRIX's `objectserver` at its database (every ~6
minutes, up to 4 s; 4.1 s made up).

**Left**, by core 1 over the board's boot (above: the shared routines
21-25%, the blocks' own code 13-14%, the dispatcher 9-10%, the CPU's C
paths ~10%, critical sections ~5% then 2.6% since the syncs, the wait
check now 4.5%, translating 2%, idle ~13%) and over a play's start's
MIPS-bound first phase (above, at 2.56 MB without a flush: the routines
36.6%, the blocks 19.6%, the dispatcher 11.8%, the wait check ~8% and the
TLB in C ~5% before their steps, the DSP's waits 7.3%, the new code ~4%);
its second phase is the DSP's on core 0 (item 9), but it runs faster
than real time: the made-up sound is the first phase's, ~2/3 the
MIPS's own work and ~1/3 core 1 waiting at its DSP syncs ("A play's
made-up sound, counted on both cores", 2026-12-14). The JR table took a
third of the dispatches and showed that their count isn't what the
board waits on: the routines the blocks call and the code they run are.

1. **The loads' and stores' routines** (SW 8.6-12.5% of the boot, LW
   6-6.6%; a play's start's first phase SW 11.7% since its one store, LW
   12.6%: its refills ~3.7%, the TLB's lookup ~3%, the call ~2.4%):
   SW's time is the emulated RAM's writes into PSRAM (one store or four
   the same: the wait moves, above), LW's its ~40 instructions and the
   call into it; the D-cache model in PSRAM cost ~0.7% of core 1 by
   the samples after its tag's load (the cache counters said much more:
   a stall lands on whatever instruction next needs the line). A
   miss's refill and uncached RAM are in the routines since 2026-12-10
   (above: ~5% of core 1 out of C). Fewer instructions on a load's or
   store's way don't pay on their own: a block's pages kept by base
   register took a sixth of the RISC-V instructions away and moved
   neither a play's start nor the boot ("A block's pages by base
   register", 2026-12-15: ~6-7 P4 clocks a RISC-V instruction in the
   burst, the memory's). Counted since (2026-12-16, "Where the burst's
   clocks go"): the D-cache model's two arrays were most of core 1's
   data lines, now side by side ("The caches' words side by side": the
   CPU's own work 15-20% faster, a play's made-up sound ~30% less),
   and then the page by base register paid ("again", 2026-12-16: the
   blocks and routines 9% less, the made-up sound a quarter less again).
   What could: the code's fetches (0.6-0.7 lines
   from the L2 a MIPS instruction, 22% of core 1 in the burst), the
   emulated RAM's streams through the L2; the call into the routine (a
   quarter to two fifths of a short routine's samples); the
   interpreter's I-cache refills straight from the bus's RAM (`refill`
   and `bus_fetch` ~2.4% of the boot).
2. **The dispatcher** (5.2% of the boot since COP0 went on in the
   chain, 6.9% before, 9-10% before the longer chains; ~400 clocks a
   turn; measured above). Its turns by what ended the one before (the
   host's desktop, 12.6 M; "Why chains end", "Longer chains", "COP0
   without leaving the chain" and "Blocks for the caches isolated",
   above): JR targets not in the table 3.6 M (item 8; 2.2 M with 4,096
   entries, 48 KB more of the arena), no block at the PC 3.5 M, the
   chain's time 2.8 M (half end at blocks that had 1,024 clocks, a sixth
   are the idle loop's checks that pass it), exceptions 0.7 M, exits not
   linked yet 0.8 M, one instruction interpreted (an interrupt, a delay
   slot) 0.42 M. A play's 10 s on the Tab5 (~103,000, most of it at rest
   after the play's start: the idle loop's checks are ~30,000): out of
   time 43,000, JR misses 24,000, interpreted 14,000, no block 7,000.
   Its lookup's PSRAM reads are
   a third of a turn (a small table of the last blocks found in internal
   RAM, or the bucket's first block kept in the table itself).
3. **MIPS registers kept in RISC-V registers** inside a block (each
   instruction loads and stores mips_t's now; 21.8 RISC-V instructions a
   MIPS instruction on the host): fewer instructions and smaller blocks,
   written back before every call and exit; the blocks' own code is
   13-14% of the boot. Counted 2026-12-16 ("What the RISC-V instructions
   are"): ~3% of the instructions; not worth it. The routines' byte
   swaps (~12%: the emulated RAM in host-order words) are more.
4. **The caches' syncs**: through the L1 caches only since 2026-12-10
   (above: critical sections 7.1% -> 3.9% of a play's start); a
   translation and the links made right after it in one critical section
   could take a little more.
5. **The flushes**: none in 36 plays at 3.5 MB (2026-12-13; twenty
   with the heat counters cleared before), 13-14 while booting; the arena
   2.9 of 3.5 MB after the plays, and a flush in the 13 minutes at rest
   after them: a longer session fills it. Dropping the oldest part
   instead of everything was tried and is worse (above); keeping blocks
   by use would meet the same cycle. The largest single source of
   made-up sound left is IRIX's `objectserver` (above; 2.3 s at rest
   once): its calls across pages are linked since the stubs, its speed
   about the same.
6. **A load's or store's record in one word** (two now, ~8 bytes a
   block): the PC from the block's pre-header, the clocks and the index
   in the other.
7. **The FPU through C** (stage 3's last item: the R3010's instructions
   end a block now).
8. **What the JR table leaves** (a quarter of the turns since `jr k0;
   rfe` goes through it, 2026-12-13): its misses, a third of the
   exception returns among them (an EPC is any instruction: many more
   targets for its 1,024 entries; a larger table: 94% at 2,048 entries
   for the kernel's in the simulation, or the returns' own).
9. **The DSP's headroom** (not where a play's made-up sound comes, after
   all: "A play's made-up sound, counted on both cores", above; core 0
   is saturated only once the machine runs faster than real time again;
   ~75-80% busy in steady playback): esp32emu's DSP translator taking
   the SSI's fast interrupts in blocks (`interrupts()` 11-15% of core
   0), and the words it still hands to the core (`jit_words` 7-10%).
   esp32emu's: every emulator built on it shares the change. Tried
   2026-12-14: a DSP block took the SSI's fast interrupts where a frame
   stopped it (exact: esp32emu's runcheck, sgi_host's playback the same
   to the sample), but the Tab5's core 0 and the made-up sound didn't
   move: 55,000 of a play's ~440,000 frames came while a block ran, the
   rest while hdsp.lod waits idle (a frame there ~1,270 P4 clocks,
   esp32emu's `D`) or runs outside blocks (its DMA handler's patched
   JMP: `jit_words`), so it was reverted. Counted the same day: 81-90%
   of the frames come to the idle wait; `idle_frames()` takes them
   there, ~1,430 -> ~1,110 P4 clocks a frame. Left: the dispatcher's
   blocks of ~6 instructions (`jit_run` ~8% of core 0) and the words
   outside blocks. Counted by path on 2026-12-16 ("The DSP on core 0 by
   path", above): at a play's start the frames 31% of the DSP, blocks
   27%, words outside blocks 18%, other interrupts 11%, the dispatcher
   9%; the handover cheap. The vectors' words worked out once took an
   idle frame 7% cheaper; next, in that order: the idle frame rewritten
   whole (~15-20 ms a play estimated), bus accesses from blocks, blocks
   across JSR/RTS/Jcc.
