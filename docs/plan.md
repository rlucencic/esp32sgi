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
| `components/mips/` | The CPU (phase 2): a MIPS interpreter, MIPS I with the R3000's CP0 (its TLB, the KU/IE stack, RFE, the cache isolation the PROM uses to size the caches) and the R3010's FPU first; MIPS III with the R4000's CP0 (its TLB, 64-bit modes, Count/Compare) later in the same core, chosen by the model. Knows nothing of SGI: memory and devices through the machine's callbacks, the six interrupt lines in |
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

## Dependencies

- **The boot PROM** (SGI's, now HPE's; never released): MAME's `indigo`
  set names three 256 KB dumps (4.0.1 Rev C and D); its files have their
  16-bit words byte-swapped, which the loader undoes. Not downloaded: the
  user decides; not in git.
- **IRIX** (never open source): MAME's software list and archive.org items
  (hardware.md lists them; not downloaded).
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
