# Next work: the SGI emulator (esp32sgi and sdlsgi), phase 2, the MIPS CPU

You're continuing an emulator of Silicon Graphics' MIPS workstations. It
runs on the M5Stack Tab5 (ESP32-P4) as `~/Development/esp32sgi` and in SDL 3
as `~/Development/sdlsgi`. Both projects are git repos on `main`, public on
GitHub under rlucencic.

The first machine is the IRIS Indigo R3000 (IP12): a 33 MHz R3000A,
MIPS I, with an R3010A FPU, running IRIX 4.0.5 to 5.3. The user chose it
because the Tab5 comes first and slower machines before faster ones. The
Indy (R4000/R4400, MIPS III) follows later on the same core.

## Read first

1. `esp32sgi/TODO.md`: the user's original brief, kept as the to-do list
   (written for the Indy; it applies to the Indigo first). Phase 1 is
   ticked.
2. `esp32sgi/docs/plan.md`: the plan, the layout, the phases for the IP12,
   the risks.
3. `esp32sgi/docs/hardware.md`: the IP12's hardware first, the Indy's
   after, every fact with its source; contradictions and open questions at
   the end.
4. `esp32sgi/CLAUDE.md` and `sdlsgi/CLAUDE.md`.
5. The shared runtimes: `../esp32emu/CLAUDE.md` and `../sdlemu/CLAUDE.md`.

Text extracts of the documents are in `~/Development/sgi-dl/2026-12-04/docs/`.
The CPU's primary sources are the IDT R30xx Family Software Reference
Manual (`R3000.pdf`, the ISA, CP0, caches and FPU) and the IDT R3051
hardware manual.

The sister project `../esp32sun` (a SPARCstation 1, started the same day)
already went through the same phases. Copy its structure:
- `components/sparc`: CPU, disassembler, `test/` with LLVM-assembled
  programs, a round trip and a Unicorn comparison;
- `components/sun4c/test`: test PROMs of its own;
- `components/sun4c/host`: a host runner with traces.

## Where it stands

Phase 1 is done:
- the projects, settings (Model, Memory) and status rows;
- the boot PROM found and put in big-endian order (MAME's dumps have
  their 16-bit words swapped), and named by MAME's dumps' CRC-32s.

There is no CPU yet (`components/mips` not started). On 2026-12-05 the R3000/
R3010 manuals (`[R30xx]`, `[R3051]`, `[R3000A]`, `[R4K]`) were checked and
the `[R30xx]` errata and R3000A cache/delay-slot/TLB details recorded in
`docs/hardware.md`, and the Unicorn test oracle venv (`~/.venvs/unicorn`,
Unicorn 2.1.4) was set up on the Linux PC. No PROM dump is on this machine:
it is SGI's copyright. Ask the user before downloading one; `hardware.md`
says where dumps and IRIX media are.

## Phase 2: the MIPS CPU (`components/mips`)

- **Portable C, independent of SGI.** All memory goes through the
  machine's callbacks (address, size, read/write, fetch); the six
  interrupt lines come in from outside. The model is a parameter (R3000
  now; R4000/MIPS III later), so a later SGI machine doesn't need a new
  core.
- **MIPS I, as the R3000 does it:**
  - 32 registers, HI/LO, the branch delay slot;
  - the load delay slot: the next instruction doesn't see the loaded
    value;
  - no LL/SC, no 64-bit;
  - ADD/ADDI/SUB overflow traps;
  - MULT/DIV with their HI/LO.
- **The R3000's CP0:**
  - Index, Random (counting down through 8-63), EntryLo, EntryHi, Context,
    BadVAddr, Status, Cause, EPC, PRId 0x0230;
  - the 64-entry fully associative TLB with TLBR/TLBWI/TLBWR/TLBP;
  - kuseg, kseg0, kseg1 and kseg2;
  - the UTLB miss vector apart from the general one, and BEV;
  - the KU/IE three-level stack and RFE;
  - Cause.BD and the exception codes.
  - Cache isolation (Status IsC, SwC) matters: the PROM sizes and tests
    the caches with it. Read the R30xx manual's chapter on caches and
    decide how far to model them (a way to answer the PROM's tests
    faithfully).
- **The R3010 FPU:** single and double, FCR0/FCR31, its exceptions. It can
  follow the integer unit, but the PROM probes it (FCR0's Imp).
- **Cycle counts:** the R3000's (single cycle mostly, MULT/DIV latencies
  through HI/LO interlocks). The machine's time is the CPU's clocks.
- **A disassembler.**
- **Tests:**
  - programs assembled with LLVM: `/usr/lib/llvm-18/bin/llvm-mc -triple=mips -mcpu=mips1 -filetype=obj`
    then `llvm-objcopy -O binary`. Write position-independent code or use
    `.org`: there's no linker;
  - a disassembler round trip;
  - random instructions against Unicorn's MIPS (QEMU's, a test oracle
    only; nothing of it in the emulator). Unicorn is MIPS32 with
    interlocks and a MIPS32 CP0, so compare only what MIPS I shares:
    avoid load-delay hazards and CP0 in that comparison. Load delays and
    CP0 get their own assembled programs;
  - plant a few bugs to check the tests catch them (esp32sun did).

  A Unicorn venv is already installed on the Linux PC at `~/.venvs/unicorn`
  (Unicorn 2.1.4; if missing elsewhere: `python3 -m venv ~/.venvs/unicorn && ~/.venvs/unicorn/bin/pip install unicorn`).
- **Speed matters later:** a 33 MHz R3000 runs about 25 million
  instructions a second at best. esp32sun's SPARC interpreter manages 8-9%
  of a 20 MHz machine on the P4, so the Indigo will need a translating
  core eventually (MIPS to RISC-V; esp32ami's 68EC020 translator in
  `../esp32ami/components/amiga/jit*.c` is the model).
  - Keep the interpreter clean and correct: it stays the reference.
  - Decide registers' width with the Tab5 in mind: 32-bit for MIPS I is
    cheaper on a 32-bit RISC-V; MIPS III's 64-bit registers can be the
    later model's.

Then phase 3 (the IP12: the PIC's memory banks and bus errors, INT2 and
the 8254, the PROM at 0x1FC00000) and phase 4 (the PROM on the Z85C30
serial console). esp32sun's `components/sun4c/z8530.c` is a
machine-independent Z8530 to reuse: move it to esp32emu's components
when two projects use it, and build all projects after that change.

## Rules the user expects

- **The Tab5 first, then SDL; slower and earlier CPUs before faster and
  later ones.**
- Build and test after every meaningful change. Don't claim a feature
  works until it was built and tested; report what was verified and what
  wasn't.
- **Accuracy:** write from documentation. NetBSD's sgimips (BSD) serves as
  documentation for the IP12's undocumented chips. MAME, GXemul and Linux
  only to compare behaviour or for facts, never copied. No placeholder
  behaviour presented as emulation.
- Keep `TODO.md` (tick items with a note of how they were checked),
  `CLAUDE.md` and the docs current. Their style is terse and factual, with
  dates (YYYY-MM-DD) and sources.
- **Commits:** small logical commits on `main` with descriptive messages
  in the repos' style. Push only when the user asks.
- **Flashing:** it restarts the Tab5 (it runs esp32sun now) and ends the
  user's session: say so before flashing. A full `flash` writes the PROM
  partition from `roms/ip12prom.bin`.
- Never commit ROMs, IRIX media or private data (WiFi names, IPs, SD card
  contents).
