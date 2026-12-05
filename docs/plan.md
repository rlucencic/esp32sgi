# esp32sgi and sdlsgi: the implementation plan

Written 2026-12-04, at the start, from the esp32emu and sdlemu runtimes
and their machines as they are, and from the Sun SPARCstation project
started the same day (esp32sun and sdlsun), which this one follows. The
hardware facts, with sources: [hardware.md](hardware.md).

## The order

The brief names the Indy first. The user's direction the same day: these
emulators are tried on the Tab5 first, then in SDL, faster and later CPUs
later. So the first machine is the slowest SGI workstation that runs IRIX:
**the IRIS Indigo R3000 (IP12)**, a 33 MHz R3000A (MIPS I, 32-bit) with an
R3010A FPU (the user's choice), IRIX 4.0.5 to 5.3. The Indy (IP24: an
R4000/R4400/R4600/R5000, MIPS III, 64-bit, 100-200 MHz) comes after it on
the same MIPS core grown to MIPS III, then the Indigo2.

## What the runtimes give (and this project doesn't redo)

esp32emu (the boards) and sdlemu (the desktop) run a machine described by
an `emu_machine_t`: the screen and its scaling, the emulation task paced by
the frame clock, sound, the keyboard as HID usages and the mouse, the setup
screen (rows of choices, the Disks page), settings (NVS on the board,
`settings.ini` through `emu/nvs.h` on the desktop), the data folder and
disk images (`disks.h`), the console (line commands, screenshots, typing),
the web page and its JSON status, the debugger's protocol (emudbg). A
machine plugs in through its glue: `main/main.c` here, `src/main.c` in
sdlsgi. The machine itself is platform independent C, in this repo's
`components/`, which sdlsgi compiles (as sdlpc compiles esp32pc's).

Reusable, but bound to their machines today: esp32pc's 8254 (`pit.c`) and
8042 (`kbc.c`), the Macs' Z8530 SCC (in their `chips.c`), esp32sun's
Z8530 (`z8530.c`, machine independent: the IP12's Z85C30s are the same
chip; the Indy's 85CX30 a superset). A chip both projects use moves to
esp32emu's components when the second user comes (esp32emu's rule: every
board's project built after a change there).

## Layout

| Path | What |
|---|---|
| `main/main.c`, `main/settings.c` | The Tab5's glue: memory, settings (NVS `sgi`), the boot PROM from its partition, status, console |
| `../sdlsgi/src/main.c`, `src/settings.c` | The SDL glue: the same, the boot PROM from `~/sdlemu/sgi/roms` |
| `components/mips/` | The CPU (phase 2, below): a MIPS interpreter, MIPS I with the R3000's CP0 (its TLB, the KU/IE stack, RFE, the cache isolation the PROM uses to size the caches) and the R3010's FPU first; MIPS III with the R4000's CP0 (its TLB, 64-bit modes, Count/Compare) later in the same core, chosen by the model. Knows nothing of SGI: memory and devices through the machine's callbacks, the six interrupt lines in |
| `components/sgi/` | The workstations: the models and their PROMs (`sgi.c`, phase 1), then the IP12 (phase 3 on): the PIC (memory banks, the bus error), INT2 and its 8254, HPC1.5 (SCSI and Ethernet DMA, the PBUS), the Z85C30s (serial ports, keyboard, mouse), the DP8573A clock, the 93C56 NVRAM, the WD33C93 SCSI, the Seeq 8003, LG1 graphics; `host/` a runner without SDL, `test/` tests |
| `docs/` | This plan, the hardware reference |

## Phases (TODO.md's, for the IP12)

1. **Foundation** (done 2026-12-04): esp32sgi for the Tab5 and sdlsgi on
   sdlemu, settings (Model, Memory), the boot PROM found, put in the CPU's
   byte order and recognised (MAME's dumps by CRC-32), status.
2. **The MIPS CPU**: MIPS I (the delay slots: branch and load), the R3000's
   CP0 and TLB, exceptions, the R3010 FPU; a disassembler; tests:
   programs assembled with LLVM (`llvm-mc -triple=mips -mcpu=mips1`), and
   random instructions against Unicorn's MIPS (QEMU's, a test oracle only).
3. **The IP12**: memory (the PIC's banks), the PIC's registers and its bus
   errors, INT2's interrupts, the 8254, the PROM at 0x1FC00000.
4. **Firmware**: the PROM on the serial console (the SCC; NVRAM, clock),
   its self-tests and its command monitor.
5. **Storage and IRIX**: HPC1.5's SCSI DMA, the WD33C93, disks and CD-ROMs,
   `sash`, IRIX 4.0.5 and 5.3.
6. **Graphics and input**: LG1 (REX, VC1, the colour map), the keyboard and
   mouse; then the PROM's console on the screen.
7. **Networking and speed**: the Seeq 8003 through HPC1.5, profiles, a
   translating core if the interpreter can't keep up.

## The CPU (phase 2, 2026-12-05)

`components/mips`: an interpreter, the reference any later translating
core is checked against. Decisions and why:

- **32-bit registers.** MIPS I is 32-bit and the Tab5's RISC-V is too;
  MIPS III's 64-bit registers can be the R4000 model's, in the same
  component, when the Indy comes.
- **The machine through callbacks** with physical addresses (the CPU does
  the segments, the TLB and the caches): fetch, read (1, 2, 4 bytes),
  write (1-4: SWL/SWR's three-byte stores). A failed fetch or read is
  IBE/DBE; a store can't take a bus error on the R3000 ([R30xx] table
  3.2: the write buffer), so `write` returns nothing and the machine
  reports a failed write itself (the IP12's PIC: an interrupt). Six
  interrupt inputs and four CpCond inputs as levels; `mips_run(until)`,
  `mips_end_run()` from a callback (esp32sun's pattern).
- **Both delay slots exactly**, as the pipeline has them: `pc`/`npc` for
  the branch's slot (`delay` marks it for EPC/BD); a load's value in
  flight (`ld_reg`/`ld_val`) written after the next instruction read its
  operands, that instruction's own write winning (it writes back a stage
  later), LWL/LWR merging with the value in flight, MFC0/MFC1/CFC1 the
  same, an exception letting the load in flight complete ([R30xx] §6's
  refill handler relies on it).
- **Exceptions precise**, taken by `mips_exception()`; interrupts between
  instructions (EPC the interrupted one). The pipeline puts an
  instruction's own data-TLB and address errors above an interrupt
  arriving with it ([R3051] table 5.6); we take the interrupt first, the
  other exception follows when the instruction is retried: the same two
  exceptions, in the other order.
- **The TLB**: a full compare of the 64 entries (two matches: TS), with
  the last entry matched kept for fetches and for data (forgotten on any
  TLB write or EntryHi write, so a duplicate is always found).
- **The caches: modelled as the hardware has them**, which is how the
  PROM's sizing and tests get the hardware's answers. Per word a tag
  (the physical address), a valid bit and the data, direct mapped, the
  sizes and the refill block (1-32 words, the R3000A's reset options)
  from the model; the R3000A's external caches have a tag per word.
  Write-through: a word store always updates the cache, a partial one
  merges into a hit and leaves a miss alone; a miss refills its block
  from memory; a hit is served from the cache without a bus access. IsC
  sends every load and store to the D-cache (uncached ones too): loads
  return the data whatever the tag, CM says whether the tag matched;
  word stores write data and tag, partial ones invalidate. SwC swaps the
  roles. Why the whole model and not only isolation: with isolation alone
  [R30xx] ch. 5's `_size_cache` and `flush_cache` already come out right
  (they write before they read), but a cache test that fills lines with
  cached loads, or reads stale data after an uncached store, or a
  probe of tags ([R30xx] ch. 5 "Testing and probing"), would get answers
  no R3000 gives. The price: 8 bytes a cached word (128 KB for the
  Indigo's 32 + 32 KB, the machine's memory); time: on the Linux PC a
  loop of loads, stores and ALU ran 43.8 M instructions/s cached against
  52.3 M/s uncached through a test bus that only indexes an array (the
  IP12's bus decode, banks and devices, will cost more than that one;
  measure on the Tab5 in phase 3); and memory changed
  behind the caches (DMA) isn't seen until software invalidates, as on
  the hardware. A translating core will have to keep the arrays right for
  isolated reads (stale-instruction behaviour it may give up: correct
  software flushes).
- **Timing**: one clock an instruction; MFHI/MFLO wait for MULT's 12 and
  DIV's 36 clocks ([R30xx] table 13.1's late results); the FPU's latencies
  the same way (one wait for its last operation, before any FP access);
  cache misses and uncached accesses cost what the machine's callbacks
  add. Not counted: exception entry, a MULT/DIV started while another
  runs.
- **The R3010** through the host's IEEE arithmetic in the same format
  under FCR31's rounding mode (`<fenv.h>`, `-frounding-math`); what it
  leaves to the kernel's emulator ([R30xx] ch. 8: denormals, NaNs,
  underflow, division by zero, invalid, conversions out of range) sets
  UnImp and its interrupt. On the P4 doubles are libgcc's soft-float,
  which follows the F extension's rounding mode and flags (frm, fflags):
  not run on the board yet.

Planted bugs (2026-12-05), one at a time, each caught by programs.py:
no load delay; BLTZAL/BGEZAL linking only when taken; CM inverted (the
[R30xx] ch. 3 erratum); RFE not popping the old pair; SWR's byte mask a
byte short; DIV's remainder unsigned; SUB's overflow by ADD's rule; kseg2
misses through the UTLB vector; EPC not backed up to the branch in a
delay slot; partial stores invalidating a hit instead of merging; the
FPU's round up and down swapped; the disassembler's branch targets from
the branch instead of its slot. diff.py caught the five the ISA shows
(the link, SWR, DIV, SUB, the rounding), roundtrip.py the disassembler's.

## The IP12 (phase 3, and phase 4 under way: 2026-12-05)

`components/sgi/ip12.c` (`include/ip12.h`) around the CPU, its chips each a
file of their own with no machine in it (esp32sun's layout): `pit8254.c`
(the 8254), `dp8573.c` (the clock), `eeprom93cs56.c` (the NVRAM),
`wd33c93.c` (the SCSI chip, no targets yet); the Z85C30s are esp32emu's
`z8530` (shared with esp32sun), the screen's terminal esp32emu's `term`.
`host/` runs the real PROM (`sgi_host <PROM> [ms]`), `test/` tests it all.
Decisions and why:

- **Time is the CPU's clocks** (33 MHz; 33 a microsecond, the 8254's
  counter 2 pulse). Devices plan their next event; a write that makes one
  sooner ends the CPU's slice (esp32sun's pattern). Wait states are
  estimates (no IP12 bus timing is documented): a memory word through the
  bus 2 clocks, a PROM word 12, the PIC 4, HPC1.5 and its PBUS 8, writes
  free (the write buffer).
- **Memory through the PIC's MEMCFG**, a table of the 64 4 MB units of the
  local space rebuilt on each write (a RAM access: one lookup). A bank's
  SIMMs show again through a larger window, an empty bank reads the bus's
  last word: the PROM's sizing needs both (docs/hardware.md).
- **Absent hardware is a bus error** on reads (DBE/IBE) and the PIC's Int5
  on writes, logged once, except where the PROM shows the hardware can't
  time out: the graphics space with no board (its LG1 probe is unguarded)
  and the 4D/3x's third SCC (the PBUS's fixed cycles). Chips every Indigo
  has are emulated as far as the PROM needs them, no further: the WD33C93A
  (its PROM code runs before the console), the DSP's SRAM (memory: no DSP
  runs, so no audio processor), HPC1.5's DMA and DSP interface registers
  (kept: nothing moves), the MDACs (latches).
- **The 8254 isn't stepped**: a counter's count and OUT are closed forms of
  the pulses since its count was loaded, and its CLK's pulses those of a
  steady clock or of another counter's OUT edges; reads and the next edge
  cost the same at any rate. GATE is tied high (modes 1 and 5 never
  start). The timer interrupts latch on OUT's rising edge (ours: the
  sources say "latched", not which edge).
- **The NVRAM** is the 93CS56 bit-banged through HPC1.5's aux register,
  every instruction of its data sheet (protect register included); a new
  one carries the PROM's own defaults and checksum (its algorithm read from
  the PROM, checked against its writes), the console on serial port 1.
- **Speed on the host** (the Linux PC, -O2): the PROM to hinv (37 s of
  machine time, 98 M instructions) in 1.1 s without a hook (86 M
  instructions a second or more: machine_test), 2.2 s in sgi_host, whose
  trace hook peeks every instruction (39-58 M a second). The Tab5's speed
  isn't measured yet (not flashed).

Planted bugs (2026-12-05), one at a time, each caught: the 8254's mode 2
OUT rising a pulse early (chips_test); INT2's local 0 mask ignored
(t_int2); the timer clear leaving the latch set (t_timer never ends); the
WD33C93A's selection timeout halved (chips_test, t_timer); a bank mirrored
at 4 MB instead of its size (t_mem, the host memory checks, the PROM's
hinv); SYSID saying no FPU (t_pic, the PROM's hinv).

## Storage (phase 5, 2026-12-05)

- **The targets are esp32emu's** (`components/scsi`, shared with
  esp32sun's NCR 53C90): this repo has the controller (wd33c93.c), the DMA
  (HPC1.5's channel in ip12.c), which drives SGI fitted (sgi_drives.c) and
  the images (sgi_storage.c, one file for both hosts: POSIX calls, which
  the ESP-IDF's VFS serves from the SD card).
- **A transaction runs at once, its interrupt later**: the chip carries a
  command through the target's phases as far as it can (a phase it waits
  on: the DMA channel stopped, a byte for or from the processor) and plans
  the interrupt at the time the bus would have taken (4 us to interpret
  a command, 3 to select, 0.25 a byte: ours). Data reaches memory before
  the interrupt says so, which software can't tell. The drives' seek and
  rotation (the targets' busy_us) aren't added: IRIX would idle through
  them on the Tab5's slow CPU.
- **The WD33C93A's FIFO is larger** (512 bytes, not 12): data in from the
  target waits there for the DMA channel; the HPC moves whole runs.
- **ATN**: the chip drives the targets' ATN line (esp32emu's
  scsi_attention()): held, a target stays in MESSAGE OUT between
  messages, so the PROM's SDTR after its Identify reaches it and gets
  MESSAGE REJECT. (Before esp32emu had the line, wd33c93.c took a target
  waiting for its command under ATN as still in MESSAGE OUT.)
- **Ethernet as an empty segment**: sash and IRIX probe the Seeq 8003; it
  and HPC1.5's channels are emulated, frames going nowhere, until phase 7
  brings a host network.

Planted bugs (2026-12-05), one at a time, each caught: the HPC ignoring
the end of the chain (t_scsi); HPC3's descriptor order (t_scsi); the
status byte not kept in the target LUN register; data in dropped when the
DMA channel stops; a short data phase not terminated; the service
required code without its bit 3 (chips_test); an interrupt taken before
the next instruction's fetch (programs.py).

## Graphics and input (phase 6, 2026-12-05)

- **The DUARTs as ESCCs** (`escc.c`): a layer over esp32emu's Z8530
  rather than a copy of it (the Sun uses the NMOS part): WR7', the
  extended reads, the four-byte transmit FIFO, local loopback. Where it
  belongs in the end: an ESCC option in esp32emu's z8530.
- **The keyboard and mouse** (`sgikbd.c`) from IRIX's keyboard(7) and
  mouse(7); bytes onto the SCC's lines at the line's pace (the SCC's
  receive queue); a receiver that isn't listening loses the keyboard's
  bytes, the mouse keeps its motion.
- **LG1** (`lg1.c`): its state and 2 MB in the host's memory (PSRAM on the
  Tab5: the CPU reaches it only through the bus's slow path). Every REX
  command drawn at once (no busy time). What each register and bit does
  came from NetBSD (the PROM's part), the PROM's register test, and IRIX's
  kernel driver and X server (read, then traced): docs/hardware.md. The
  picture through the VC1's display IDs to the Bt479's segments, the
  pop-up planes and the cursor through segment 3; a line key per row (the
  presenter redraws only changed rows; the cursor's rows as it moves).
- **The glue**: the keys go to what the screen shows; LG1 by default; the
  NVRAM's console follows the Graphics row.

Planted bugs (2026-12-05), each caught by chips_test: no extended RR14;
the FIFO's interrupt modes swapped; loopback characters onto the line; TBE
from the core alone; the keyboard's up bit 0x40; the mouse's Y down
positive; auto-repeat after 0.5 s; middle and right buttons swapped;
XSTARTI 11 bits; rows always downwards; ZPATTERN LSB first; XYMOVE's sign;
a copy without its row buffer; logic op 6 as OR; VC1 register 0x22
unmasked; no board revision; the DAC counting before it stores; identical
TLB entries as a shutdown (programs.py).

## Dependencies

- **The boot PROM** (SGI's, now HPE's; never released): MAME's `indigo`
  set names three 256 KB dumps (4.0.1 Rev C and D); its files have their
  16-bit words byte-swapped, which the loader undoes. Downloaded
  2026-12-05 to `~/Development/sgi-dl/2026-12-05/prom/` (the user's call);
  never in git; Rev C in `roms/ip12prom.bin` (gitignored).
- **IRIX** (never open source): MAME's software list and archive.org items
  (hardware.md lists them). Downloaded 2026-12-05 to
  `~/Development/sgi-dl/2026-12-05/irix/` from bitsavers (the user's
  pointer, forums.sgi.sh): IRIX 5.3 (813-0119-006, Nov 1994), whose
  volume header has `sashIP12`, the IP12's standalone shell: phase 5's
  target; and 4.0.5H (812-0064-018), which its label limits to the Indigo²
  RealityEngine, Crimson Extreme and Challenge M (no IP12 sash): not the
  IP12's. Never in git.
- **Documentation**: no IP12 chip specification (PIC, HPC1.5, INT2, LG1)
  is public; NetBSD's sgimips (BSD) documents them, MAME (BSD-3-Clause) and
  the PROM's behaviour confirm. The Indy's chips have SGI's own specs.
- **Windows**: sdlemu builds on Linux and macOS only (WSL 2 meanwhile).

## Risks

- **Speed on the Tab5**: esp32sun's SPARC interpreter runs a 20 MHz
  SPARCstation at 8-9% of real speed on the P4 (~240 clocks an
  instruction). A 33 MHz R3000 (about 25 million instructions a second at
  its best) needs ~15 P4 clocks an instruction for real time: an
  interpreter won't, a translating core might (esp32ami's 68EC020 got one:
  ~55% to 100%). MIPS is friendlier to translate than SPARC (no register
  windows, no condition codes), and the Tab5 runs RISC-V: one 32-bit RISC
  onto another. Phase 2's interpreter stays the reference; the speed work
  is phase 7's, measured on the PROM and IRIX's boot first.
- **The PROM's self-tests and the IP12's undocumented chips**: each answer
  must be the hardware's, from NetBSD's drivers and the PROM's own use
  (where the sources disagree, hardware.md lists it: the PIC's SYSID bits,
  the SCC's clock, the SCSI chip's clock).
- **The LG1's video timing** isn't documented (60 Hz assumed for the
  picture until VC1 is understood).
